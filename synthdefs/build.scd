// Compiles the Totems SynthDefs. Run through the build_synthdefs target, or:
//   sclang -D build.scd MANIFEST_DIR OUTPUT_DIR
// Boots no server. Exits 0 on success and 1 on any error.
(
var status = 0;   // exit does not return from the script, so it is called once, at the end
{
    var args = thisProcess.argv, manifests, out, defs, check;
    if(args.size < 2) { Error("Usage: sclang -D build.scd MANIFEST_DIR OUTPUT_DIR").throw };
    manifests = args[args.size - 2].standardizePath;
    out = args[args.size - 1].standardizePath;
    File.mkdir(out);

    // One percussive envelope for every voice: dur is the whole envelope, and its end frees the synth.
    ~voice = { |source, out, amp, dur, pan|
        var attack = min(0.005, dur / 4);
        var env = EnvGen.ar(Env.perc(attack, dur - attack, 1, -4), doneAction: 2);
        OffsetOut.ar(out, Pan2.ar(source * amp * env, pan));
    };
    ~safe = { |freq| freq.clip(20, SampleRate.ir * 0.45) };

    defs = [
        SynthDef(\totems_sine_v1, { |out = 0, freq = 440, amp = 0.06, dur = 0.2, pan = 0|
            ~voice.(SinOsc.ar(~safe.(freq)), out, amp, dur, pan);
        }),
        SynthDef(\totems_pulse_v1, { |out = 0, freq = 440, amp = 0.06, dur = 0.2, pan = 0, cutoff = 1800, width = 0.5|
            ~voice.(RLPF.ar(Pulse.ar(~safe.(freq), width), ~safe.(cutoff), 0.4), out, amp, dur, pan);
        }),
        SynthDef(\totems_noise_v1, { |out = 0, freq = 440, amp = 0.06, dur = 0.2, pan = 0|
            ~voice.(BPF.ar(WhiteNoise.ar, ~safe.(freq), 0.3), out, amp, dur, pan);
        }),
        // A bass line in the manner of the 303. glide is where the pitch starts, in semitones from freq.
        SynthDef(\totems_acid_v1, { |out = 0, freq = 110, amp = 0.2, dur = 0.15, pan = 0, cutoff = 400, res = 0.75, env = 3, wave = 0, glide = 0|
            var attack = min(0.003, dur / 4), release = min(0.02, dur / 4);
            var level = EnvGen.ar(Env([0, 1, 0.6, 0], [attack, dur - attack - release, release]), doneAction: 2);
            var pitch = ~safe.(freq * (glide * EnvGen.ar(Env([1, 0], [0.07], \sin))).midiratio);
            var source = SelectX.ar(wave, [Saw.ar(pitch), Pulse.ar(pitch, 0.5, 0.8)]);
            var sweep = ~safe.(cutoff * (2 ** (env * EnvGen.ar(Env.perc(0.002, 0.18, 1, -4)))));
            var body = MoogFF.ar(source * 0.7, sweep.min(12000), res * 3.7);
            OffsetOut.ar(out, Pan2.ar(LeakDC.ar((body * (4 + (res * 6))).tanh) * amp * level, pan));
        }),
        SynthDef(\totems_kick_v1, { |out = 0, freq = 48, amp = 0.6, dur = 0.35, pan = 0, punch = 0.6|
            var drop = EnvGen.ar(Env.perc(0, 0.09, 1, -6)), knock = EnvGen.ar(Env.perc(0, 0.02, 1, -4));
            var level = EnvGen.ar(Env.perc(min(0.002, dur / 4), dur - min(0.002, dur / 4), 1, -3), doneAction: 2);
            var body = SinOsc.ar(freq * (1 + (drop * punch * 7)), 0, 1.4).tanh;
            var click = LPF.ar(WhiteNoise.ar, 5000) * knock * punch * 0.3;
            OffsetOut.ar(out, Pan2.ar((body + click) * 1.25 * amp * level, pan));
        }),
        SynthDef(\totems_clap_v1, { |out = 0, freq = 1300, amp = 0.3, dur = 0.25, pan = 0|
            var hands = Env([0, 1, 0.1, 1, 0.1, 1, 0.1, 1, 0], [0.001, 0.009, 0.001, 0.009, 0.001, 0.009, 0.001, 0.2], -3);
            var level = EnvGen.ar(Env([1, 1, 0], [dur * 0.5, dur * 0.5]), doneAction: 2);
            var noise = WhiteNoise.ar;
            var sound = BPF.ar(noise, ~safe.(freq), 0.7, 3) + HPF.ar(noise, 5000, 0.2);
            OffsetOut.ar(out, Pan2.ar(sound * EnvGen.ar(hands) * amp * level, pan));
        }),
        SynthDef(\totems_hat_v1, { |out = 0, freq = 8000, amp = 0.12, dur = 0.05, pan = 0|
            var metal = Pulse.ar([205.3, 304.4, 369.6, 522.7, 540, 800] * 1.7).sum * 0.3;
            ~voice.(HPF.ar(HPF.ar(metal + WhiteNoise.ar(0.8), ~safe.(freq)), ~safe.(freq)), out, amp, dur, pan);
        }),
        // A slow swell: it rises for the first two fifths of dur and falls for the rest.
        SynthDef(\totems_pad_v1, { |out = 0, freq = 220, amp = 0.1, dur = 2, pan = 0, cutoff = 1200|
            var level = EnvGen.ar(Env([0, 1, 0], [dur * 0.4, dur * 0.6], \sin), doneAction: 2);
            var pitch = ~safe.(freq);
            var source = (Saw.ar(pitch * [0.996, 1, 1.004]).sum * 0.33) + SinOsc.ar(pitch * 0.5, 0, 0.3);
            OffsetOut.ar(out, Pan2.ar(LPF.ar(source, ~safe.(cutoff)) * amp * level, pan));
        }),
        SynthDef(\totems_master_v1, { |out = 0, inBus = 16, gain = 0.5, ceiling = 0.9|
            var sig = LeakDC.ar(In.ar(inBus, 2)) * Lag.kr(gain, 0.01);
            Out.ar(out, Limiter.ar(sig, ceiling, 0.005));
        })
    ];

    check = { |def|
        var desc = def.asSynthDesc;
        var names = desc.controls.select { |c| c.name.notNil }.collect { |c| c.name.asString };
        if(desc.hasGate) { Error("% must not have a gate".format(def.name)).throw };
        if(def.name.asString != "totems_master_v1") {
            var json = (manifests +/+ def.name ++ ".json").parseJSONFile;
            var listed = json["controls"];
            if(json["def"] != def.name.asString) { Error("% manifest names another definition".format(def.name)).throw };
            if(names.includesEqual("out").not) { Error("% has no out control".format(def.name)).throw };
            if(desc.canFreeSynth.not) { Error("% never frees itself".format(def.name)).throw };
            if(names.reject { |n| n == "out" }.asSet != listed.keys.collect(_.asString).asSet) {
                Error("% controls differ from its manifest: %".format(def.name, names)).throw
            };
            desc.controls.do { |c|
                var name = c.name.asString;
                if(name != "out" and: { (c.defaultValue - listed[name][0].asFloat).abs > 1e-6 }) {
                    Error("% default for % differs from its manifest".format(def.name, name)).throw
                }
            }
        }
    };

    defs.do { |def| check.(def) };
    defs.do { |def|
        def.writeDefFile(out);
        if(File.exists(out +/+ def.name ++ ".scsyndef").not) { Error("Could not write %".format(def.name)).throw };
        ("TOTEMS built " ++ def.name).postln;
    };
}.try { |e|
    ("TOTEMS ERROR " ++ e.errorString).postln;
    status = 1;
};
status.exit;
)
