# LOOP LAB

Loop station a 4 tracce (VST3, AU, standalone) che registra l'audio in ingresso, con modo Loop e modo Sequenza. Progetto personale.

- `engine/`  motore in C++ senza dipendenze
- `plugin/`  plugin JUCE 9
- `ui/`      interfaccia
- `tests/`   prove del motore, del salvataggio e dell'interfaccia

macOS (firma locale): copia `LOOP LAB.vst3` in `~/Library/Audio/Plug-Ins/VST3/`, poi

    xattr -dr com.apple.quarantine "$HOME/Library/Audio/Plug-Ins/VST3/LOOP LAB.vst3"

Windows: copia la cartella `LOOP LAB.vst3` in `C:\Program Files\Common Files\VST3\`.
