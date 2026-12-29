# Sets SCLANG and SCSYNTH when an installation can be found. Neither is needed to build the editor.
set(_sc_hints /Applications/SuperCollider.app/Contents/MacOS /Applications/SuperCollider.app/Contents/Resources
  "$ENV{ProgramFiles}/SuperCollider-3.14.1" "$ENV{ProgramFiles}/SuperCollider-3.13.0" "$ENV{ProgramFiles}/SuperCollider")
find_program(SCLANG sclang HINTS ${_sc_hints})
find_program(SCSYNTH scsynth HINTS ${_sc_hints})
