# EfxBundlePro - Audio Workspace / Vocal Editor

## Compilar
    cmake -S . -B build -A x64
    cmake --build build --config Release
    ctest --test-dir build -C Release
En GitHub: suba TODO el contenido (incluida la carpeta .github) a la raiz del repositorio; el VST3 queda en Actions > Artifacts.

## Integrar en el EfxBundlePro existente
1. Copie `Source/VocalEditor/` y anada Dsp.cpp, Workspace.cpp y EditorView.cpp a `target_sources`.
2. Enlace `juce_audio_utils` y `juce_dsp`; defina `JUCE_USE_MP3AUDIOFORMAT=1`.
3. Processor: miembro `ve::Workspace workspace;`, llame `prepare` en prepareToPlay y `process` al inicio de processBlock.
   Guarde `workspace.save()` junto a su propio estado.
4. Editor: herede de `juce::DragAndDropContainer` y anada `ve::EditorView` como componente.
5. Sus DSP: construya el Workspace con un `ve::EngineRack` propio (ver `makeDefaultEngines`).
`Source/Plugin.cpp` es el host minimo de ejemplo; no sustituya el suyo por este.

## Uso
- DRAW: arrastrar sobre la onda y elegir efecto. Clic derecho: cambiar efecto.
- MOVE / RESIZE: arrastrar cuerpo o bordes; Shift+arrastrar desplaza solo el audio procesado.
- Regla: clic mueve el cursor, arrastrar define el loop. Ctrl+rueda: zoom.
- AUTO: sugerencias punteadas con OK (aceptar), ... (modificar) y X (rechazar).
- DRAG TO DAW: el nombre del WAV indica el pre-roll (preNNNms); coloque el clip esos ms antes.
- Standalone: para grabar, quite el silencio de entrada en Options > Audio/MIDI Settings.
