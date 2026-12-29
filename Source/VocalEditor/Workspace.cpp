#include "Workspace.h"

namespace ve
{
class Workspace::Job : public juce::ThreadPoolJob
{
public:
    Job (Workspace& w, int g)
        : ThreadPoolJob ("render"), owner (w), id (g), source (w.master), tree (w.regions.createCopy()),
          sourceRate (w.masterRate), rate (w.sessionRate), tempo (w.bpm.load()) {}

    JobStatus runJob() override
    {
        if (id != owner.generation.load()) return jobHasFinished;
        auto out = render (*source, sourceRate, tree, rate, tempo, owner.rack,
                           [this] { return shouldExit() || id != owner.generation.load(); });
        if (out != nullptr && id == owner.generation.load())
        {
            const juce::SpinLock::ScopedLockType l (owner.resultLock);
            owner.result = std::move (out);
            owner.resultReady = true;
        }
        return jobHasFinished;
    }

private:
    Workspace& owner;
    const int id;
    const BufferPtr source;
    const juce::ValueTree tree; // copia profunda: el hilo no toca el arbol vivo
    const double sourceRate, rate, tempo;
};

Workspace::Workspace (EngineRack r) : rack (std::move (r))
{
    formats.registerBasicFormats(); // WAV, AIFF, FLAC, Ogg, MP3
    regions.addListener (this);
    startTimerHz (30);
}

Workspace::~Workspace()
{
    stopTimer();
    regions.removeListener (this);
    pool.removeAllJobs (true, 10000);
}

void Workspace::prepare (double sr, int numInputs)
{
    if (! juce::approximatelyEqual (sr, sessionRate)) dirty = true;
    sessionRate = sr;
    inputChannels = juce::jlimit (1, 2, numInputs);
}

void Workspace::process (juce::AudioBuffer<float>& buffer, juce::AudioPlayHead* head)
{
    const int n = buffer.getNumSamples();
    bool host = false, hasHostTime = false;
    double hostTime = 0;

    if (head != nullptr)
        if (auto p = head->getPosition())
        {
            if (auto b = p->getBpm()) bpm = *b;
            if (auto s = p->getTimeSignature()) beatsPerBar = s->numerator;
            if (auto t = p->getTimeInSeconds()) { hostTime = *t; hasHostTime = true; }
            host = p->getIsPlaying() && hasHostTime;
        }
    hostPlaying = host;

    if (capturing.load())
    {
        const juce::SpinLock::ScopedTryLockType l (captureLock);
        if (l.isLocked() && capturing.load() && (host || ! captureNeedsHost))
        {
            if (! captureAnchored) { captureAnchor = host ? hostTime : 0.0; captureAnchored = true; }
            const int count = juce::jmin (n, captureBuffer.getNumSamples() - captured.load());
            for (int c = 0; c < captureBuffer.getNumChannels() && c < buffer.getNumChannels() && count > 0; ++c)
                captureBuffer.copyFrom (c, captured, buffer, c, 0, count);
            captured += juce::jmax (0, count);
        }
        return; // la entrada pasa sin cambios mientras se captura
    }

    if (! host && ! playing.load()) return; // detenido: pasa la entrada

    const juce::SpinLock::ScopedTryLockType l (playLock);
    if (! l.isLocked() || playing_ == nullptr) return;

    const auto& audio = playing_->audio;
    const double sr = playing_->sampleRate;
    double pos = host ? hostTime - anchor.load() : position.load();
    const double a = loopStart.load(), b = loopEnd.load(), end = audio.getNumSamples() / sr - playing_->leadIn;
    const bool loop = ! host && loopOn.load() && b - a > 0.01;

    buffer.clear();
    for (int done = 0; done < n;)
    {
        if (loop && (pos >= b || pos < a - 0.001)) pos = a;
        int count = n - done;
        if (loop) count = juce::jlimit (1, count, (int) std::ceil ((b - pos) * sr));

        const auto index = (juce::int64) std::llround ((pos + playing_->leadIn) * sr);
        const int skip = (int) juce::jlimit ((juce::int64) 0, (juce::int64) count, -index);
        const int avail = (int) juce::jlimit ((juce::int64) 0, (juce::int64) (count - skip), audio.getNumSamples() - (index + skip));
        for (int c = 0; c < buffer.getNumChannels() && avail > 0; ++c)
            buffer.copyFrom (c, done + skip, audio, juce::jmin (c, 1), (int) (index + skip), avail);

        done += count;
        pos += count / sr;
    }

    position = pos;
    if (! host && ! loop && pos >= end) { playing = false; position = 0.0; }
}

void Workspace::timerCallback()
{
    juce::MemoryBlock state;
    {
        const juce::ScopedLock l (stateLock);
        state.swapWith (pendingState);
    }
    if (state.getSize() > 0) apply (state);

    if (capturing.load() && captured >= captureBuffer.getNumSamples()) stopCapture();

    if (resultReady.load())
    {
        std::shared_ptr<const Rendered> fresh;
        {
            const juce::SpinLock::ScopedLockType l (resultLock);
            fresh = std::move (result);
            resultReady = false;
        }
        auto keep = published; // los buffers antiguos se liberan aqui, nunca en el hilo de audio
        published = fresh;
        {
            const juce::SpinLock::ScopedLockType l (playLock);
            playing_.swap (fresh);
        }
        changed();
    }

    if (! juce::approximatelyEqual (renderedBpm, bpm.load())) dirty = true;

    if (dirty && master != nullptr)
    {
        dirty = false;
        renderedBpm = bpm.load();
        pool.addJob (new Job (*this, ++generation), true);
    }
}

juce::Result Workspace::import (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr) return juce::Result::fail ("Formato no reconocido");
    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > reader->sampleRate * 600)
        return juce::Result::fail ("El audio esta vacio o supera 10 minutos");

    auto b = std::make_shared<Buffer> ((int) juce::jmin (2u, reader->numChannels), (int) reader->lengthInSamples);
    if (! reader->read (b.get(), 0, b->getNumSamples(), 0, true, true))
        return juce::Result::fail ("No se pudo leer el archivo");
    setMaster (std::move (b), reader->sampleRate, 0.0);
    return juce::Result::ok();
}

void Workspace::setMaster (BufferPtr b, double sr, double newAnchor)
{
    ++generation;
    playing = false;
    position = 0.0;
    master = std::move (b);
    masterRate = sr;
    anchor = newAnchor;
    regions.removeAllChildren (nullptr);
    undo.clearUndoHistory();
    loopStart = 0.0;
    loopEnd = getDuration();
    {
        const juce::SpinLock::ScopedLockType l (playLock);
        playing_.reset(); // published mantiene viva la memoria
    }
    published.reset();
    dirty = true;
    changed();
}

void Workspace::startCapture (bool waitForHost)
{
    stop();
    Buffer fresh (inputChannels, (int) (sessionRate * 300)); // 5 min, reservado fuera del hilo de audio
    fresh.clear();
    const juce::SpinLock::ScopedLockType l (captureLock);
    std::swap (captureBuffer, fresh);
    captured = 0;
    captureAnchored = false;
    captureNeedsHost = waitForHost;
    capturing = true;
    changed();
}

void Workspace::stopCapture()
{
    Buffer taken;
    {
        const juce::SpinLock::ScopedLockType l (captureLock);
        capturing = false;
        std::swap (taken, captureBuffer);
    }
    if (captured > 0)
    {
        taken.setSize (taken.getNumChannels(), captured.load(), true);
        setMaster (std::make_shared<Buffer> (std::move (taken)), sessionRate, captureAnchor);
    }
    changed();
}

void Workspace::addRegion (const Region& r)
{
    undo.beginNewTransaction();
    regions.appendChild (r.toTree(), &undo);
}

void Workspace::runAuto()
{
    if (master == nullptr) return;
    undo.beginNewTransaction ("AUTO");
    for (int i = regions.getNumChildren(); --i >= 0;)
        if (regions.getChild (i)[ID::suggested]) regions.removeChild (i, &undo);
    for (auto& r : analyse (*master, masterRate, bpm.load()))
        regions.appendChild (r.toTree(), &undo);
}

void Workspace::play()
{
    if (loopOn && (position < loopStart || position >= loopEnd)) position = loopStart.load();
    playing = true;
}

juce::Result Workspace::exportWav (const juce::File& file) const
{
    if (published == nullptr || isRendering()) return juce::Result::fail ("Render en curso, espere un momento");
    file.deleteFile();
    std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
    if (stream == nullptr) return juce::Result::fail ("No se pudo crear el archivo");
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), published->sampleRate, 2, 32, {}, 0));
    if (writer == nullptr) return juce::Result::fail ("No se pudo escribir el WAV");
    stream.release(); // ahora pertenece al writer
    return writer->writeFromAudioSampleBuffer (published->audio, 0, published->audio.getNumSamples())
               ? juce::Result::ok() : juce::Result::fail ("Error de escritura");
}

juce::MemoryBlock Workspace::save() const
{
    juce::ValueTree state ("WORKSPACE");
    state.setProperty ("rate", masterRate, nullptr);
    state.setProperty ("anchor", anchor.load(), nullptr);
    state.appendChild (regions.createCopy(), nullptr);

    if (master != nullptr) // float 32 sin perdidas dentro del proyecto del DAW
    {
        juce::MemoryBlock audio;
        juce::MemoryOutputStream out (audio, false);
        out.writeInt (master->getNumChannels());
        for (int c = 0; c < master->getNumChannels(); ++c)
            out.write (master->getReadPointer (c), sizeof (float) * (size_t) master->getNumSamples());
        out.flush();
        state.setProperty ("audio", audio, nullptr);
    }
    juce::MemoryBlock data;
    juce::MemoryOutputStream out (data, false);
    state.writeToStream (out);
    out.flush();
    return data;
}

void Workspace::load (const void* data, int size)
{
    juce::MemoryBlock block (data, (size_t) size);
    if (juce::MessageManager::existsAndIsCurrentThread()) { apply (block); return; }
    const juce::ScopedLock l (stateLock);
    pendingState.swapWith (block);
}

void Workspace::apply (const juce::MemoryBlock& data)
{
    const auto state = juce::ValueTree::readFromData (data.getData(), data.getSize());
    if (! state.hasType ("WORKSPACE")) return;

    if (auto* audio = state["audio"].getBinaryData())
    {
        juce::MemoryInputStream in (*audio, false);
        const int channels = in.readInt();
        if (channels < 1 || channels > 2) return;
        auto b = std::make_shared<Buffer> (channels, (int) ((audio->getSize() - 4) / (sizeof (float) * (size_t) channels)));
        for (int c = 0; c < channels; ++c)
            in.read (b->getWritePointer (c), (int) sizeof (float) * b->getNumSamples());
        setMaster (std::move (b), state["rate"], state["anchor"]);
    }
    regions.removeAllChildren (nullptr);
    for (const auto& child : state.getChildWithName (ID::REGIONS))
        regions.appendChild (child.createCopy(), nullptr);
}
}
