#pragma once
#include "Workspace.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace ve
{
/** Interfaz completa del editor vocal; puede incrustarse en cualquier editor del plugin. */
class EditorView : public juce::Component,
                   private juce::ChangeListener,
                   private juce::Timer,
                   private juce::ScrollBar::Listener
{
public:
    EditorView (Workspace&, bool isStandalone);
    ~EditorView() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    class Wave;
    struct DragButton : juce::TextButton
    {
        using TextButton::TextButton;
        std::function<void()> onDragOut;
        bool sent = false;
        void mouseDown (const juce::MouseEvent& e) override { sent = false; TextButton::mouseDown (e); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! sent && e.getDistanceFromDragStart() > 6) { sent = true; onDragOut(); }
        }
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void refresh();
    void select (juce::ValueTree);
    void showEffectMenu (juce::ValueTree);
    void setFx (juce::ValueTree, Fx);
    void dragToDaw();
    void chooseFile();

    Workspace& ws;
    const bool standalone;
    juce::ValueTree selected;
    std::unique_ptr<Wave> wave;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::TextButton importB { "IMPORT AUDIO" }, recordB { "RECORD / CAPTURE" }, autoB { "AUTO" },
        selectB { "SELECT" }, drawB { "DRAW" }, moveB { "MOVE / RESIZE" },
        playB { "Play" }, pauseB { "Pause" }, stopB { "Stop" }, loopB { "Loop" }, snapB { "Snap" },
        undoB { "Undo" }, redoB { "Redo" }, acceptAllB { "Aceptar todo" };
    DragButton dragB { "DRAG TO DAW" };

    juce::Slider zoomH, zoomV, tempo;
    juce::ScrollBar scroll { false };
    juce::Label zoomHL, zoomVL, tempoL, status;

    // Inspector de la region seleccionada
    juce::ComboBox fxBox;
    std::array<juce::Slider, 4> knobs; // mix, p1, p2, p3
    std::array<juce::Label, 4> knobLabels;
    juce::TextButton acceptB { "Aceptar" }, removeB { "Eliminar" };
};
}
