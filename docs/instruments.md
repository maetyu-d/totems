# Adding an instrument

An instrument is two files: a compiled SynthDef and a manifest describing its controls. Totems never runs `.scd` files.

## 1. Write the SynthDef

Every voice is a single note that ends by itself.

~~~supercollider
SynthDef(\my_bell_v1, { |out = 0, freq = 440, amp = 0.06, dur = 0.5, pan = 0|
    var attack = min(0.005, dur / 4);
    var env = EnvGen.ar(Env.perc(attack, dur - attack, 1, -4), doneAction: 2);
    var sig = SinOsc.ar(freq.clip(20, SampleRate.ir * 0.45) * [1, 2.76], 0, [1, 0.4]).sum;
    OffsetOut.ar(out, Pan2.ar(sig * amp * env, pan));
}).writeDefFile("/path/to/folder");
~~~

- It needs an `out` control. Totems sets it, so leave it out of the manifest.
- It must free itself (`doneAction: 2`) and have no `gate`.
- Use `OffsetOut` for exact timing.

## 2. Write the manifest

Save it beside the compiled file as `my_bell_v1.json`. Each control is default, lowest, highest, unit.

~~~json
{
  "schema": 1,
  "key": "bell",
  "def": "my_bell_v1",
  "file": "my_bell_v1.scsyndef",
  "maxLifetimeSec": 9,
  "controls": {
    "freq": [440, 20, 18000, "Hz"],
    "amp": [0.06, 0, 0.25, "linear"],
    "dur": [0.5, 0.01, 8, "s"],
    "pan": [0, -1, 1, "bipolar"]
  }
}
~~~

`key` is the name shown in the chooser. Values outside a range are clamped, with a warning on the block.

## 3. Import it

Stop playback, then **Sound, Instruments…, Import…** and choose the `.json`. Totems compares control names and defaults with the compiled file and says what does not match.

It cannot tell from the file whether a voice frees itself. If one outlives `maxLifetimeSec` by half a second, Totems frees it and names it in the server log.

## The built-in ones

Their source is `synthdefs/build.scd`, with manifests in `synthdefs/manifests/`. Rebuild them with:

~~~sh
cmake --build --preset dev --target build_synthdefs
~~~
