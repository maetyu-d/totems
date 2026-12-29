# Third-party licences

| Component | Licence | How Totems uses it |
|---|---|---|
| Qt 6 (Core, Gui, Widgets, Network; Test for the tests) | LGPL 3.0, or commercial | Linked dynamically. A distributed package must include the licence text and let people replace the Qt libraries. Qt's own notices cover the libraries inside it, among them HarfBuzz, FreeType, PCRE2 and libpng |
| SuperCollider (scsynth, sclang) | GPL 3.0 or later | Not included. scsynth runs as a separate program that the user installs, and Totems talks to it over a local connection. sclang is used only to compile the SynthDefs |

The compiled SynthDefs in `synthdefs/compiled` come from this project's own `synthdefs/build.scd`.

Totems itself has no licence file yet. Choose one before sharing it.
