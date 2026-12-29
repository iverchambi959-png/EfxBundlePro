#include "EditorView.h"

namespace ve
{
namespace
{
const juce::Colour background (0xff151921), panel (0xff1f242e), lead (0xffa45cf0), synced (0xfff2e3c4);
constexpr int rulerHeight = 26;
}

class EditorView::Wave : public juce::Component
{
public:
    enum class Tool { select, draw, move };
    Tool tool = Tool::draw;
    bool snap = true;
    double pps = 100, viewStart = 0, vzoom = 1; // pixeles por segundo

    explicit Wave (EditorView& o) : owner (o) {}

    void rebuild()
    {
        if (owner.ws.getMaster() != shownMaster)
        {
            shownMaster = owner.ws.getMaster();
            fill (original, shownMaster.get(), owner.ws.getMasterRate());
        }
        if (owner.ws.getRendered() != shownRender)
        {
            shownRender = owner.ws.getRendered();
            fill (processed, shownRender != nullptr ? &shownRender->audio : nullptr,
                  shownRender != nullptr ? shownRender->sampleRate : 44100);
        }
        repaint();
    }

    double leadIn() const                { return shownRender != nullptr ? shownRender->leadIn : 0.0; }
    float xOf (double t) const           { return (float) ((t - viewStart) * pps); }
    double timeOf (float x) const        { return viewStart + x / pps; }

    double snapped (double t) const
    {
        if (! snap) return t;
        const double grid = 15.0 / owner.ws.bpm.load(), anchor = owner.ws.getAnchor(); // semicorchea
        return std::round ((t + anchor) / grid) * grid - anchor;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (background);
        auto lanes = getLocalBounds().withTrimmedTop (rulerHeight);
        const auto top = lanes.removeFromTop (lanes.getHeight() / 2).reduced (0, 2);
        const auto bottom = lanes.reduced (0, 2);
        g.setColour (panel);
        g.fillRect (top);
        g.fillRect (bottom);
        drawGrid (g);

        const double duration = owner.ws.getDuration(), visible = getWidth() / pps;
        g.setColour (lead);
        if (duration > 0) draw (g, original, top, 0.0, duration, visible);
        g.setColour (synced);
        if (shownRender != nullptr)
            draw (g, processed, bottom, -shownRender->leadIn,
                  shownRender->audio.getNumSamples() / shownRender->sampleRate, visible);

        g.setFont (12.0f);
        g.setColour (juce::Colours::white.withAlpha (0.7f));
        g.drawText ("ORIGINAL", top.reduced (6), juce::Justification::topLeft);
        g.drawText ("PROCESADO", bottom.reduced (6), juce::Justification::topLeft);

        if (duration <= 0)
            g.drawText (owner.ws.isCapturing() ? "Capturando..." : "Importe o capture audio para empezar",
                        getLocalBounds(), juce::Justification::centred);

        for (const auto& tree : owner.ws.regions) drawRegion (g, tree);

        if (dragging == Drag::create)
        {
            g.setColour (juce::Colours::white.withAlpha (0.2f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (juce::jmin (anchorTime, dragTime)), (float) rulerHeight,
                                                                    xOf (juce::jmax (anchorTime, dragTime)), (float) getHeight()));
        }
        g.setColour (juce::Colours::gold);
        g.fillRect (xOf (owner.ws.getPosition()), 0.0f, 1.5f, (float) getHeight());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        owner.grabKeyboardFocus();
        anchorTime = dragTime = snapped (timeOf (e.position.x));
        dragging = Drag::none;

        if (e.y < rulerHeight)
        {
            owner.ws.seek (timeOf (e.position.x));
            dragging = Drag::loop;
            return;
        }

        for (int i = owner.ws.regions.getNumChildren(); --i >= 0;)
        {
            auto tree = owner.ws.regions.getChild (i);
            const auto box = boxOf (Region::from (tree));
            if (! box.contains (e.position)) continue;

            if (Region::from (tree).suggested && e.position.y < box.getY() + 20 && e.position.x < box.getX() + 60)
            {
                const int button = (int) ((e.position.x - box.getX()) / 20); // aceptar, modificar, rechazar
                owner.ws.undo.beginNewTransaction();
                if (button == 0)      { tree.setProperty (ID::suggested, false, &owner.ws.undo); owner.select (tree); }
                else if (button == 1) { owner.select (tree); owner.showEffectMenu (tree); }
                else                  owner.ws.regions.removeChild (tree, &owner.ws.undo);
                return;
            }

            owner.select (tree);
            if (e.mods.isPopupMenu()) { owner.showEffectMenu (tree); return; }
            if (tool == Tool::move)
            {
                grabbed = Region::from (tree);
                owner.ws.undo.beginNewTransaction();
                dragging = e.mods.isShiftDown() ? Drag::offset
                         : e.position.x < box.getX() + 8 ? Drag::left
                         : e.position.x > box.getRight() - 8 ? Drag::right : Drag::body;
                return;
            }
            if (tool == Tool::select) return;
            break;
        }

        if (tool == Tool::draw && owner.ws.getDuration() > 0) dragging = Drag::create;
        else { owner.select ({}); owner.ws.seek (timeOf (e.position.x)); }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        dragTime = snapped (timeOf (e.position.x));
        const double duration = owner.ws.getDuration(), delta = dragTime - anchorTime;

        if (dragging == Drag::loop && std::abs (delta) > 0.01)
        {
            owner.ws.loopStart = juce::jmax (0.0, juce::jmin (anchorTime, dragTime));
            owner.ws.loopEnd = juce::jmax (anchorTime, dragTime);
            owner.ws.loopOn = true;
            owner.loopB.setToggleState (true, juce::dontSendNotification);
        }

        auto t = owner.selected;
        auto* um = &owner.ws.undo;
        const double end = grabbed.start + grabbed.length;

        if (dragging == Drag::body)
            t.setProperty (ID::start, juce::jlimit (0.0, juce::jmax (0.0, duration - grabbed.length), grabbed.start + delta), um);
        else if (dragging == Drag::offset)
            t.setProperty (ID::offset, grabbed.offset + delta, um);
        else if (dragging == Drag::left)
        {
            const double s = juce::jlimit (0.0, end - 0.05, grabbed.start + delta);
            t.setProperty (ID::start, s, um);
            t.setProperty (ID::length, end - s, um);
        }
        else if (dragging == Drag::right)
            t.setProperty (ID::length, juce::jlimit (0.05, juce::jmax (0.05, duration - grabbed.start), grabbed.length + delta), um);

        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging == Drag::create)
        {
            const double a = juce::jmax (0.0, juce::jmin (anchorTime, dragTime));
            const double b = juce::jmin (owner.ws.getDuration(), juce::jmax (anchorTime, dragTime));
            if (b - a > 0.03)
            {
                owner.ws.addRegion (Region::withDefaults (Fx::reverse, a, b - a));
                auto tree = owner.ws.regions.getChild (owner.ws.regions.getNumChildren() - 1);
                owner.select (tree);
                owner.showEffectMenu (tree);
            }
        }
        dragging = Drag::none;
        repaint();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown())
            owner.zoomH.setValue (owner.zoomH.getValue() * (w.deltaY > 0 ? 1.2 : 0.83));
        else
            owner.scroll.setCurrentRangeStart (viewStart - (w.deltaY + w.deltaX) * 200.0 / pps);
    }

private:
    enum class Drag { none, create, body, left, right, offset, loop };

    void fill (juce::AudioThumbnail& t, const Buffer* b, double sr)
    {
        t.clear();
        if (b == nullptr) return;
        t.reset (b->getNumChannels(), sr, b->getNumSamples());
        t.addBlock (0, *b, 0, b->getNumSamples());
    }

    void draw (juce::Graphics& g, juce::AudioThumbnail& t, juce::Rectangle<int> lane, double offset, double length, double visible)
    {
        const double from = juce::jmax (viewStart, offset), to = juce::jmin (viewStart + visible, offset + length);
        if (to <= from) return;
        lane.setLeft ((int) xOf (from));
        lane.setRight ((int) xOf (to));
        t.drawChannels (g, lane, from - offset, to - offset, (float) vzoom);
    }

    void drawGrid (juce::Graphics& g)
    {
        const double beat = 60.0 / owner.ws.bpm.load(), anchor = owner.ws.getAnchor();
        const int perBar = juce::jmax (1, owner.ws.beatsPerBar.load());
        const int step = beat * pps >= 24 ? 1 : perBar * juce::jmax (1, (int) std::ceil (40.0 / (beat * perBar * pps)));
        g.setFont (11.0f);

        for (auto i = (juce::int64) std::ceil ((viewStart + anchor) / beat); ; ++i)
        {
            const float x = xOf (i * beat - anchor);
            if (x > getWidth()) break;
            if (i % step != 0) continue;
            const bool bar = i % perBar == 0;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.25f : 0.1f));
            g.fillRect (x, (float) (bar ? 0 : rulerHeight / 2), 1.0f, (float) getHeight());
            if (bar && i >= 0)
            {
                g.setColour (juce::Colours::lightgrey);
                g.drawText (juce::String (i / perBar + 1) + ".1", (int) x + 3, 0, 50, 13, juce::Justification::left);
            }
        }
        if (owner.ws.loopOn.load())
        {
            g.setColour (juce::Colours::gold.withAlpha (0.5f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (owner.ws.loopStart), rulerHeight - 7.0f,
                                                                    xOf (owner.ws.loopEnd), (float) rulerHeight));
        }
    }

    juce::Rectangle<float> boxOf (const Region& r) const
    {
        return { xOf (r.start), rulerHeight + 20.0f, (float) (r.length * pps), getHeight() - rulerHeight - 24.0f };
    }

    void drawRegion (juce::Graphics& g, const juce::ValueTree& tree)
    {
        const auto r = Region::from (tree);
        const auto box = boxOf (r);
        const juce::Colour colour (info (r.fx).colour);
        g.setColour (colour.withAlpha (r.suggested ? 0.12f : 0.3f));
        g.fillRect (box);
        g.setColour (tree == owner.selected ? juce::Colours::white : colour);

        if (r.suggested)
        {
            juce::Path outline, dashed;
            outline.addRectangle (box);
            const float dashes[] { 5.0f, 4.0f };
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
            g.fillPath (dashed);
        }
        else
            g.drawRect (box, 1.5f);

        const double pre = r.fx == Fx::reverse ? r.p[0] : r.fx == Fx::reverb ? r.p[2] : 0.0;
        if (pre >= 1) // zona de pre-audio
        {
            g.setColour (colour.withAlpha (0.15f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (r.start + r.offset - pre * 0.001), box.getBottom() - box.getHeight() * 0.4f,
                                                                    xOf (r.start + r.offset), box.getBottom()));
        }

        g.setFont (12.0f);
        g.setColour (juce::Colours::white);
        if (r.suggested)
        {
            const char* symbols[] { "OK", "...", "X" };
            for (int i = 0; i < 3; ++i)
            {
                const juce::Rectangle<float> b (box.getX() + 20.0f * i, box.getY(), 19.0f, 18.0f);
                g.setColour (i == 0 ? juce::Colours::darkgreen : i == 1 ? juce::Colours::darkslategrey : juce::Colours::darkred);
                g.fillRect (b);
                g.setColour (juce::Colours::white);
                g.drawText (symbols[i], b, juce::Justification::centred);
            }
        }
        g.drawText (info (r.fx).name, box.withTrimmedTop (r.suggested ? 20.0f : 2.0f).withHeight (16.0f).reduced (3, 0),
                    juce::Justification::left);
    }

    EditorView& owner;
    juce::AudioThumbnailCache cache { 4 };
    juce::AudioThumbnail original { 64, owner.ws.formats, cache }, processed { 64, owner.ws.formats, cache };
    BufferPtr shownMaster;
    std::shared_ptr<const Rendered> shownRender;
    Drag dragging = Drag::none;
    Region grabbed;
    double anchorTime = 0, dragTime = 0;
};

EditorView::EditorView (Workspace& w, bool isStandalone) : ws (w), standalone (isStandalone)
{
    wave = std::make_unique<Wave> (*this);
    addAndMakeVisible (*wave);

    for (auto* b : std::initializer_list<juce::Button*> { &importB, &recordB, &autoB, &acceptAllB, &dragB, &selectB, &drawB, &moveB,
                                                          &playB, &pauseB, &stopB, &loopB, &snapB, &undoB, &redoB })
        addAndMakeVisible (b);

    for (auto* b : { &selectB, &drawB, &moveB }) { b->setClickingTogglesState (true); b->setRadioGroupId (1); }
    drawB.setToggleState (true, juce::dontSendNotification);
    selectB.onClick = [this] { wave->tool = Wave::Tool::select; };
    drawB.onClick = [this] { wave->tool = Wave::Tool::draw; };
    moveB.onClick = [this] { wave->tool = Wave::Tool::move; };

    loopB.setClickingTogglesState (true);
    loopB.setToggleState (ws.loopOn, juce::dontSendNotification);
    loopB.onClick = [this] { ws.loopOn = loopB.getToggleState(); };
    snapB.setClickingTogglesState (true);
    snapB.setToggleState (true, juce::dontSendNotification);
    snapB.onClick = [this] { wave->snap = snapB.getToggleState(); };

    importB.onClick = [this] { chooseFile(); };
    recordB.onClick = [this]
    {
        if (ws.isCapturing()) ws.stopCapture();
        else ws.startCapture (! standalone); // en el DAW espera a que el transporte avance
    };
    autoB.onClick = [this] { ws.runAuto(); };
    acceptAllB.onClick = [this]
    {
        ws.undo.beginNewTransaction();
        for (auto child : ws.regions) child.setProperty (ID::suggested, false, &ws.undo);
    };
    dragB.onDragOut = [this] { dragToDaw(); };
    playB.onClick = [this] { ws.play(); };
    pauseB.onClick = [this] { ws.pause(); };
    stopB.onClick = [this] { ws.stop(); };
    undoB.onClick = [this] { ws.undo.undo(); };
    redoB.onClick = [this] { ws.undo.redo(); };

    auto setup = [this] (juce::Slider& s, juce::Label& l, const char* text, double lo, double hi, double value)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
        s.setRange (lo, hi);
        s.setValue (value, juce::dontSendNotification);
        l.setText (text, juce::dontSendNotification);
        addAndMakeVisible (s);
        addAndMakeVisible (l);
    };
    setup (zoomH, zoomHL, "Zoom H", 10, 2000, 100);
    zoomH.setSkewFactorFromMidPoint (150);
    zoomH.setNumDecimalPlacesToDisplay (0);
    setup (zoomV, zoomVL, "Zoom V", 0.25, 8, 1);
    zoomV.setNumDecimalPlacesToDisplay (2);
    setup (tempo, tempoL, "BPM", 40, 240, ws.bpm);
    tempo.setRange (40, 240, 0.1);
    zoomH.onValueChange = [this] { wave->pps = zoomH.getValue(); refresh(); };
    zoomV.onValueChange = [this] { wave->vzoom = zoomV.getValue(); wave->repaint(); };
    tempo.onValueChange = [this] { ws.bpm = tempo.getValue(); }; // el DAW tiene prioridad

    addAndMakeVisible (status);
    addAndMakeVisible (scroll);
    scroll.addListener (this);

    for (int i = 0; i < numFx; ++i) fxBox.addItem (info ((Fx) i).name, i + 1);
    fxBox.onChange = [this]
    {
        if (selected.isValid() && fxBox.getSelectedId() > 0) setFx (selected, (Fx) (fxBox.getSelectedId() - 1));
    };
    addChildComponent (fxBox);

    const juce::Identifier ids[] { ID::mix, ID::p1, ID::p2, ID::p3 };
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& s = knobs[i];
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
        s.onDragStart = [this] { ws.undo.beginNewTransaction(); };
        s.onValueChange = [this, i, id = ids[i]]
        {
            if (! knobs[i].isMouseButtonDown (true)) ws.undo.beginNewTransaction();
            if (selected.isValid()) selected.setProperty (id, knobs[i].getValue(), &ws.undo);
        };
        addChildComponent (s);
        addChildComponent (knobLabels[i]);
    }
    acceptB.onClick = [this] { ws.undo.beginNewTransaction(); selected.setProperty (ID::suggested, false, &ws.undo); };
    removeB.onClick = [this]
    {
        ws.undo.beginNewTransaction();
        ws.regions.removeChild (selected, &ws.undo);
    };
    addChildComponent (acceptB);
    addChildComponent (removeB);

    setWantsKeyboardFocus (true);
    ws.addChangeListener (this);
    startTimerHz (30);
    wave->rebuild();
}

EditorView::~EditorView()
{
    ws.removeChangeListener (this);
    scroll.removeListener (this);
}

void EditorView::paint (juce::Graphics& g) { g.fillAll (background); }

void EditorView::resized()
{
    auto area = getLocalBounds().reduced (8);
    auto row = [&area] (std::initializer_list<std::pair<juce::Component*, int>> items)
    {
        auto r = area.removeFromTop (28);
        for (auto [c, width] : items) c->setBounds (r.removeFromLeft (width).reduced (2));
        area.removeFromTop (4);
        return r;
    };
    row ({ { &importB, 120 }, { &recordB, 140 }, { &autoB, 70 }, { &acceptAllB, 100 }, { &dragB, 120 } });
    status.setBounds (row ({ { &selectB, 70 }, { &drawB, 60 }, { &moveB, 120 }, { &playB, 55 }, { &pauseB, 60 },
                             { &stopB, 55 }, { &loopB, 55 }, { &snapB, 55 }, { &undoB, 55 }, { &redoB, 55 } }));
    row ({ { &zoomHL, 60 }, { &zoomH, 220 }, { &zoomVL, 60 }, { &zoomV, 200 }, { &tempoL, 40 }, { &tempo, 200 } });

    auto inspector = area.removeFromBottom (60);
    scroll.setBounds (area.removeFromBottom (14));
    wave->setBounds (area);

    auto left = inspector.removeFromLeft (130);
    fxBox.setBounds (left.removeFromTop (28).reduced (2));
    acceptB.setBounds (left.removeFromLeft (65).reduced (2));
    removeB.setBounds (left.reduced (2));
    const int width = inspector.getWidth() / 4;
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto cell = inspector.removeFromLeft (width).reduced (4, 2);
        knobLabels[i].setBounds (cell.removeFromTop (22));
        knobs[i].setBounds (cell.removeFromTop (26));
    }
    refresh();
}

void EditorView::refresh()
{
    wave->rebuild();

    if (selected.isValid() && selected.getParent() != ws.regions) selected = {};
    const bool on = selected.isValid();
    const auto r = on ? Region::from (selected) : Region();
    fxBox.setVisible (on);
    removeB.setVisible (on);
    acceptB.setVisible (on && r.suggested);

    const auto& fx = info (r.fx);
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        const bool used = on && (i == 0 || (int) i <= fx.numParams);
        knobs[i].setVisible (used);
        knobLabels[i].setVisible (used);
        if (! used) continue;
        const ParamSpec spec = i == 0 ? ParamSpec { "Mix", 0, 1, 1 } : fx.params[i - 1];
        knobLabels[i].setText (spec.name, juce::dontSendNotification);
        knobs[i].setRange (spec.min, spec.max, spec.max - spec.min > 100 ? 1.0 : juce::approximatelyEqual (spec.max, 2.0) && juce::approximatelyEqual (spec.min, 0.0) ? 1.0 : 0.01);
        knobs[i].setValue (i == 0 ? r.mix : r.p[i - 1], juce::dontSendNotification);
    }
    if (on) fxBox.setSelectedId ((int) r.fx + 1, juce::dontSendNotification);

    const double from = -wave->leadIn(), to = juce::jmax (8.0, ws.getDuration() + 4.0), visible = wave->getWidth() / wave->pps;
    scroll.setRangeLimits (from, juce::jmax (to, from + visible), juce::dontSendNotification);
    wave->viewStart = juce::jlimit (from, juce::jmax (from, to - visible), wave->viewStart);
    scroll.setCurrentRange (wave->viewStart, visible, juce::dontSendNotification);
    wave->repaint();
}

void EditorView::scrollBarMoved (juce::ScrollBar*, double start)
{
    wave->viewStart = start;
    wave->repaint();
}

void EditorView::timerCallback()
{
    recordB.setButtonText (ws.isCapturing() ? "DETENER CAPTURA" : "RECORD / CAPTURE");
    status.setText (ws.isCapturing() ? "REC" : ws.isRendering() ? "Renderizando..." : "", juce::dontSendNotification);
    if (! tempo.isMouseButtonDown()) tempo.setValue (ws.bpm, juce::dontSendNotification);
    if (ws.isPlaying()) wave->repaint();
}

void EditorView::select (juce::ValueTree t)
{
    selected = t;
    refresh();
}

void EditorView::setFx (juce::ValueTree tree, Fx fx)
{
    if (Region::from (tree).fx == fx) return;
    auto fresh = Region::withDefaults (fx, 0, 0).toTree();
    ws.undo.beginNewTransaction();
    for (const auto& id : { ID::fx, ID::mix, ID::p1, ID::p2, ID::p3 })
        tree.setProperty (id, fresh[id], &ws.undo);
    refresh();
}

void EditorView::showEffectMenu (juce::ValueTree tree)
{
    juce::PopupMenu menu;
    for (int i = 0; i < numFx; ++i)
        menu.addColouredItem (i + 1, info ((Fx) i).name, juce::Colour (info ((Fx) i).colour));
    menu.showMenuAsync (juce::PopupMenu::Options().withParentComponent (this),
                        [safe = juce::Component::SafePointer<EditorView> (this), tree] (int result)
                        {
                            if (safe != nullptr && result > 0 && tree.getParent().isValid())
                                safe->setFx (tree, (Fx) (result - 1));
                        });
}

void EditorView::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Importar audio", juce::File(), "*.wav;*.aif;*.aiff;*.mp3;*.flac");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<EditorView> (this)] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              const auto result = safe->ws.import (fc.getResult());
                              if (result.failed())
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                          "Importar", result.getErrorMessage());
                          });
}

void EditorView::dragToDaw()
{
    // Carpeta persistente: Ableton referencia el archivo, no debe borrarse.
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("EfxBundlePro Exports");
    folder.createDirectory();
    const auto preroll = juce::roundToInt (wave->leadIn() * 1000.0);
    const auto file = folder.getNonexistentChildFile (
        "vocal_" + juce::Time::getCurrentTime().formatted ("%H%M%S") + "_pre" + juce::String (preroll) + "ms", ".wav");

    const auto result = ws.exportWav (file);
    if (result.failed()) { status.setText (result.getErrorMessage(), juce::dontSendNotification); return; }
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, &dragB);
}

bool EditorView::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::spaceKey) { if (ws.isPlaying()) ws.pause(); else ws.play(); return true; }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) return ws.undo.undo();
    if (k == juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0)) return ws.undo.redo();
    if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && selected.isValid())
    {
        removeB.onClick();
        return true;
    }
    return false;
}
}
