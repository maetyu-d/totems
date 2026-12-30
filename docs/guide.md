# Playing Totems

Totems is an instrument you play by moving coloured blocks. Each block encloses the blocks it uses. Move one while the music runs and you hear the result on the next tick.

![The first project](img/first-gesture.png)

## The first minute

1. Open Totems. An example is on the canvas and nothing is sounding. The top bar shows `● scsynth 48 kHz` when sound is ready.
2. Press **Space**. The left totem plays a pulse every 4 ticks. The triangle beside it means it is armed; an open square means parked, so silent.
3. Drag the inner **play** block, by its top row, onto the second **when** in the same totem. The pulse now comes every 3 ticks, with the same pitch and tone.
4. Undo with **Cmd+Z** (Ctrl+Z elsewhere). The first rhythm returns.
5. Press **Space** to stop.

**Panic** is Escape twice, or the red button. It silences everything and ends the sound server. The next Run starts a fresh one.

## Reading a totem

`run` holds what happens on each tick. `when` runs its contents if its first block is true. `zmod clock 4` is true on every fourth tick. `play` makes one note: the instrument first, then its controls.

![The acid demo as carved totems](img/carved-totems.png)

Each totem is one piece of material, chosen by its first sound. Its code is carved into it as panels, and each panel is painted by what the operation does:

| Panel | Operations |
|---|---|
| Orange | Structure: `when`, `if`, `do`, `let`, `lambda`, `call` |
| Teal | Rhythm: `mod`, `zmod` |
| Green | Logic: `=`, `<`, `>`, `and`, `or`, `not` |
| Pink | Arithmetic: `+`, `*`, `-`, `/`, `pow`, `rand` |
| Navy | Lists: `list`, `at`, `cycle`, `map`, `len` |
| Brown | Sound: `play` |
| Cream | Edits: `rotate`, `swap`, `trade`, `handover`, `wake`, `park` |
| Olive | Other totems: `heard`, `since`, `below`, `share` |

A panel inside another of its own colour is a shade darker. The pieces inside the panels have colours too:

| Piece | Meaning |
|---|---|
| Yellow | A sound, or a control such as `:freq` |
| Red | A whole number |
| Light blue | A decimal |
| Purple | A name, such as `clock` |

The `run` body, the faces and the ends of the ridges are left bare, so you can see the material.

| Shape | Meaning |
|---|---|
| A panel cut into the totem | An operation. Panels inside it are its inputs |
| A ridge right round the totem | A number in a list, red or light blue with bare ends. The bigger the number, the further it sticks out, so the outline shows the music |
| A groove with an inlay | A number in a control. The longer the inlay, the higher the value in its range |
| Rounded ends | A name |
| A face, with an eye on each side | A `play`. Each sound has its own eyes |
| Dashed outline | An empty place that wants something |

| Material | Sound | Material | Sound |
|---|---|---|---|
| Basalt | `kick` | Cedar | `pulse` |
| Limestone | `clap` | Jade | `pad` |
| Copper | `hat` | Flint | `noise` |
| Brass | `acid` | Marble | None: it only conducts |
| Ash wood | `sine` | Clay | A loose piece |

Sounds you import get oak, slate or iron. A piece keeps the material of the totem it came from. It shows on the ends of its ridges and as a frame round its panels, so you can see what has been moved or traded. Numbers and operations you change often become paler and polished. Both are saved with the project.

The bottom line names the selected block, and shows its current value or what is wrong with it. With nothing selected, it says what the block under the pointer does and what you can do with it.

Blocks also show how they behave:

| You see | It means |
|---|---|
| Small cells at the foot of `zmod`, `mod`, `cycle` or `at` | One cell for each step. The present step is lit while playing. In `zmod` the tall first cell is the tick that counts |
| A list item glowing | The item being read on this tick |
| A face that lights up and opens its eyes | A note sounding. The louder it is, the wider they open |
| A dimmer totem | It is parked, or a spare piece |
| Dashed rings round names | A name, and every place that uses it |

### Choosing the look

The **View** menu has:

- **Carved Totems**, on at first. Turn it off for plain blocks, with every operation in orange or brown.
- **Words Only Up Close**, off at first. It hides the words when you zoom out below 60%, leaving only the shapes.
- **Flat Blocks**, for plain blocks on a plain background. This draws fastest.
- **Monochrome**, for any of them in greys.

## Moving around

The controls at the bottom right zoom out and in, return to 100%, and **Fit** everything on screen. When part of the score is out of view, a small map appears above them: drag in it to move, or click where you want to be.

You can also drag empty canvas, scroll with two fingers, or pinch. A mouse wheel zooms.

## The land

An armed totem stands: it has a thick side and a stone plinth, and the ground rises to meet it wherever you put it. A parked one lies flat and dim, half in the earth if there is ground there. Arm or park it and it gets up or lies down, without changing its place. The map at the bottom right shows the same land, so what is playing makes the skyline.

With carved totems, one light falls on everything and follows how loud the music is: dawn when it is quiet or stopped, then day, dusk, and night at its loudest. The sun glides across the sky, and the moon comes up as it sets. The shadows and the colours of the sky go with them. They all move by the beat, so a faster tempo moves them faster. Going from dawn to full night takes at least 20 bars of four beats. When you stop, the sun glides back to dawn. **Reduced Motion** holds it at day.

Press **G**, or choose **Edit, Stand on Level Ground**, to stand every armed totem on one line with the parked ones lying below. This moves them, and Undo puts them back.

## Totems together

![Two totems trading lists, with roots lit between them](img/between-totems.png)

Totems can listen to each other, share names, stand on each other, and wake or trade with each other. Add these blocks with **Add**. Where a block needs a target, choose **Pick a target…**, then click anywhere on another totem, or on the list or number you mean.

- **Listening.** `heard` is true on the tick after a totem plays. `since` counts the ticks since it last played, or gives a million if it has not. The answer is always about the tick before, so the order of the totems never matters.
- **Sharing names.** Put `share` directly inside a `run` and name some values. Every other totem can then use those names, at the same tick, even if the one that shares is parked. Change the value once and all of them follow. Numbers, tests and lists can be shared. Each name can be shared by only one totem at a time.
- **Poles.** Drop one totem on the head of another to stand it there, or use **Edit, Stand on Another Totem…**. In the upper one, `below` is true on the very tick that the one beneath plays. Moving the base moves the pole. Drag a totem off, or choose **Step Down**, to take it away with whatever stands on it. Names shared by a totem that stands on another reach only those above it in that pole.
- **Waking and trading.** `wake` arms a totem and `park` parks one, from the next tick. `trade` exchanges two lists, and `rotate` and `swap` can also reach into other totems. These are automatic edits, so they need **Edits live**, and Undo takes them back. A list that uses a name from outside itself cannot be traded.
- **Handing over on the beat.** `handover` is a trade that is called ahead: its last number says how many ticks from now it lands. The two lists lift out and hop across, one hop to a beat, each with the number of beats left. They drop into place on the very tick that the sound changes. Freezing edits, or parking the totem that called it, calls it off.

The links run through the ground as roots: purple for shared names, orange for listening, grey for edits. Light travels along one when something passes. Lists that trade places hop across on the beat, and both places ring when they land. A plain `trade` changes the sound first, and its lists then take four beats to cross. **Flat Blocks** hides all of this, and **Reduced Motion** keeps the roots but stops the movement.

## Moving blocks

Pick a block up and it rises out of its socket. Where it can go in between two others, they part a little to show the place. Let go and it falls in, its new neighbours make room, and the gap it left closes. Aim by where the blocks rest: they part only in the drawing.

## Finding what you can do

- **Rest the pointer** on a block. It gets an outline, and the pointer changes: a hand to pick it up, a finger to press, arrows to change a number.
- **Click a block**, and buttons appear beside its totem with their keys. They stay away if they would cover another totem; the **Actions** button always has the full list.
- **Click `+ add`**, or any empty place, to choose what goes there.
- **Drag a block**, and places in view that can take it light up. A label says what will happen if you let go, or why it does not fit.
- **The top bar** has **+ Add**, undo and redo.

Press H to hide all of this along with the bars.

## Editing

| To | With the mouse | With the keyboard |
|---|---|---|
| Select | Click | Arrows; Tab for the next totem |
| Add | Click `+ add` or an empty place, or double-click the canvas | N |
| Change a value | Double-click, or drag its right edge | Enter; Alt+Up and Alt+Down step |
| Move | Drag its top row | X, arrows, Enter. Tab offers Before, After, Replace, Wrap and Canvas |
| Copy | Alt-drag | D |
| Take out | Drop on empty canvas | Shift+D |
| Arm or park | Click the mark | A |
| Fold | Click the small triangle | C |
| Delete | Click it, then **Delete** | Backspace |
| Pan | Drag the canvas, two fingers, or drag in the small map | I J K L |
| Zoom | Wheel, pinch, or the buttons at the bottom right | = and - |
| Stand on level ground | Edit menu | G |
| Fit everything | **Fit** | 0 |
| Frame the selection | | F |
| Every action | Right-click, or Actions | M |
| Hide the bars and hints | | H |

Anything a drag can do can be done with single clicks: choose **Pick Up** from the menu, then click the destination.

Useful to know:

- Dropping onto an occupied place replaces it. The old piece is parked beside the totem, never thrown away.
- If a totem becomes incomplete, it goes on playing its last complete version and shows **Playing Previous Version**. Finish it, or choose **Restore Playing Version**.
- Parking always silences a totem, complete or not.
- If a move would make a name refer to something else, Totems asks first.
- Tempo can change while playing. Ticks per beat cannot.

## The acid demo

Open **File, Open Example, Acid**. The first totem conducts: it shares **section**, **bar** and **gap**, the last being the beat of silence, with all the others. Then each part is its own totem, left to right: kick, clap, hats, 303, melody, chords with pads, and effects. It opens at their feet. Drag the canvas down, or drag in the map, to see the tops, where the lists that arrange the piece are. Click the triangles to bring parts in and out while it plays.

Things to try, all while it runs:

- Drop one of the spare lists lying on the far right onto the 303's **note** list.
- Change numbers in the **push** list: 0 is a rest, 1 a note, 2 an accent.
- Scrub `:res` on the 303, or change its `:glide` list, which sets where each note slides from, in semitones.
- Arm the dim percussion totem at the right yourself.
- Change the **bar** list in the first totem: the harmony of every part moves together.

The piece has ten sections of four bars, about 75 seconds in all, and then goes round again:

| Section | What you hear |
|---|---|
| Alone | The melody by itself at half speed, in soft tones with echoes |
| Drift | Pads swell under it and the 303 creeps in, very dark |
| Kick | A restrained kick, hats and 303 |
| Groove | Clap, open hats and chord stabs |
| Breakdown | No drums: the melody returns over pads and chords |
| Build | The 303's filter opens, with a rising hiss and a clap roll that doubles twice. Then one beat of silence |
| Drop | A crash and a deep kick, then everything at full strength with a bright 303 |
| Full drop | A second crash, and the melody joins as a lead |
| Strip down | Kick, 303 and hats |
| Outro | The melody and pads return over a soft kick |

Each part starts with a list holding one number for each section, and the present one has a white edge. 0 leaves the part out, and a bigger number is louder, so these lists are the arrangement. The 303 also has **filter**, how bright each section starts, and **climb**, how far it opens by the end. Its **duck** listens to the kick and dips the 303 just after each one. A small splash stands on the clap and plays whenever it does.

Click **Edits frozen** to make edits live, and the conductor trades bass lines between the 303 and the dim percussion totem at the right, halfway through every section. Each trade is called a bar ahead and lands on the downbeat of the third bar, the first about four seconds in. Press **0** to see the lists hop across. For the full drop the conductor also wakes that totem, which lies down again afterwards.

Notes count in semitones above A; -1 in the melody is a rest. The sums are folded, so click a small triangle to see one.

## The electropop song

Open **File, Open Example, Electropop**. It is a pop song in A at 124 beats a minute, about two minutes and twenty seconds long, and then it goes round again. It is built the same way as the acid demo: the first totem conducts, and each part is a totem of its own. Left to right they are kick and toms, claps, hats and sleigh bells, bass, sequencer, tune, choir, a second bass that plays high, and bleeps.

The conductor shares more here. **kind** says whether the section is a verse, a chorus or the middle eight. **root** is the chord of the present bar and **minor** says whether it is a minor one, so the bass, the sequencer and the choir all change chord together. Change a number in the **root** list and the whole band follows.

The song has nine sections of eight bars:

| Section | What you hear |
|---|---|
| Intro | The sequencer alone with its filter opening, and bleeps. A machine beat joins after four bars |
| Verse | Four on the floor, a bass that bounces between octaves, and the tune |
| Chorus | A crash, hand claps and sleigh bells. The choir swells on every chord and sings under the tune |
| Verse | As before, with the second bass playing a tune of its own high up |
| Chorus | As before, with a falsetto line floating over the top |
| Middle eight | The drums thin out. A soft tune over a bass that walks down a step at a time, with a minor chord on the way |
| Breakdown | No tune and no choir: the high bass, the sequencer and a stuttering kick, then a rise |
| Metal | Death metal drums alone, at half time. Two kick drums gallop for four bars and then play every sixteenth, with a snare on the third beat and a china cymbal on every beat. The snare joins the kicks through the last bar |
| Chorus | Everything, at its loudest |

Verses, the intro and the breakdown go A, F sharp minor, D, E. The chorus starts on D and takes eight bars to come home to A. Toms and a clap roll end every section.

Things to try while it runs:

- Change the numbers in the tune's **verse**, **chorus** or **middle** list. A 0 is a rest.
- Drop one of the spare lists lying on the far right onto the sequencer's **arp** list. A 4 in it is the third of the chord, major or minor as the bar needs.
- Change a part's first list, which has one level for each section, to bring it in or leave it out.
- Scrub the sequencer's `:width`, or the bass's `:res`.
- In the kick totem, change the short list `1 0 1 1` that makes the metal gallop.

Click **Edits frozen** to make edits live, and the conductor trades the sequencer's pattern with the one the dim totem at the right carries, halfway through every section but the metal one. It also wakes that totem for the last chorus, where it adds more bells.

Notes count in semitones above A, as in the acid demo. The song uses the same eight instruments, so there are no sung words: the choir is three soft swells and a sine.

## Arpeggios in phase

Open **File, Open Example, Arpeggios in phase**. It is a piece in A minor at 132 beats a minute, just under two minutes long, and then it goes round again. It puts two ideas side by side: arpeggios in the manner of Philip Glass, and two players going out of phase in the manner of Steve Reich.

The first totem conducts. It shares the three notes of the present chord as **low**, **mid** and **top**, and the bass note as **deep**. Four chords of two bars each go round all the time: A minor, F, C and E minor. Only one or two notes move by a step from each to the next.

The arpeggios:

- The second rocks between two notes at half the speed, twos against the threes.
- The third totem plays the chord's three notes round and round. Three notes do not fit the bar, so the figure falls differently every time.
- The fourth is the organ: a held bass, and in the fuller sections a low pulse.
- The fifth plays a line that climbs the chord and grows by a note in each section. Its **count** list says how many notes.

The phase:

- The two totems that look alike are two mallet players with the same twelve notes, which the conductor shares as **pattern**. They come in together in the second section.
- Every four bars the second moves one note ahead. The conductor counts this as **phase**. After twelve moves they are together again, for the last four bars.
- The clapping totem does the same with one rhythm for two pairs of hands, in the fifth, sixth and last sections.

Things to try while it runs:

- Change a number in **pattern**: both mallets change, each at its own place in the line.
- Change a number in the **low**, **mid** or **top** list: every arpeggio follows.
- Change the arpeggio's **figure**, or drop one of the spare lists at the far right onto it. The numbers 0 to 2 are the chord's notes, and 3 to 5 the same an octave up.
- Make the **count** list longer or shorter numbers, up to 6.

Click **Edits frozen** to make edits live, and the conductor trades the arpeggio's figure with the one the dim totem carries, halfway through every section. It wakes that totem for the last section, where it plays bells.

The phase moves a whole note at a time, because the instrument plays on its ticks. The slow slide between positions in Reich's own pieces is not possible here.

The sounds are `acid`, `kick`, `clap`, `hat` and `pad`, and you can use them anywhere. The echoes and the upper notes of chords are folded too.

## Totems that change themselves

Open **File, Open Example, Rotating list**. Its `rotate` moves the first item of a list to the end while you watch. Such edits need permission, and start off frozen when a project opens.

- The bar button reads **Edits off**, **Edits live** or **Edits frozen**. Click it to go live, and again to freeze.
- Freezing keeps the present order. Undo returns the order from before the changes, as one step.
- Your own edit always wins over an automatic one.
- For `rotate` and `swap`, choose **Pick a target…** in the empty place, then click the list or number, in any totem.

## Files

Projects end in `.totems`. Totems also keeps the last three automatic saves and offers the newest after a crash. A recovered project opens stopped.

## Seeing and hearing comfortably

The View menu has text sizes up to 200%, Monochrome, Flat Blocks, which removes the land, the carved edges, the sides of the totems and all their movement, and Reduced Motion, which keeps the blocks and step cells still and replaces flashes with a count. If flashes arrive before the sound, raise **Delay the flash by** in Sound Settings. The canvas is described to screen readers as a tree, with actions on every block.

## When something is wrong

| You see | Do this |
|---|---|
| `Simulation, silent` | Click it and choose **Use Sound**. If scsynth was not found, install SuperCollider, or choose scsynth in Sound Settings |
| `▲ Sound fault` | Click it to read why, then **Retry**. **Server Log…** has the detail. Your totems are safe |
| Ready but silent | Check that a totem is armed and the system output is the one you expect. scsynth uses the default output unless you name another in Sound Settings |
| The wrong device, or it was unplugged | Type the device's exact name in Sound Settings, or leave it empty for the default. Then **Restart Sound Server** |
| `tick(s) were too late and were skipped` | The computer was busy. Raise **Lookahead** in Sound Settings while stopped |
| `Parked until repaired` | A piece is missing or an instrument is not installed. Repair it, then arm the totem |
| `Edits off` and rotate has a slash | Click **Edits off** to allow it |

## Every operation

The chooser (N) lists these with your instruments. Type to search.

**Structure**

| Block | What it does |
|---|---|
| `run` | Evaluated once every tick while armed |
| `when` | Do the body only when the test is true |
| `if` | Choose one of two branches |
| `do` | Several expressions in order |
| `let` | Name a value for use inside |

**Functions**

| Block | What it does |
|---|---|
| `lambda` | A function with named inputs |
| `call` | Use a function |

**Arithmetic**

| Block | What it does |
|---|---|
| `+` | Add |
| `*` | Multiply |
| `-` | Subtract |
| `/` | Divide |
| `pow` | Raise a to the power b |
| `rand` | A repeatable random number between two bounds |

**Rhythm**

| Block | What it does |
|---|---|
| `mod` | Remainder: counts 0 to m-1 |
| `zmod` | True every m-th tick |

**Logic**

| Block | What it does |
|---|---|
| `=` | Are two numbers equal |
| `<` | Is a less than b |
| `>` | Is a greater than b |
| `and` | Both are true |
| `or` | Either is true |
| `not` | Opposite of a test |

**Lists**

| Block | What it does |
|---|---|
| `list` | An ordered list of values |
| `len` | How many items |
| `at` | Item i, wrapping around |
| `cycle` | Step through a list, one item per tick |
| `map` | Apply a function to every item |

**Sound**

| Block | What it does |
|---|---|
| `play` | Play one note at this tick |

**Edits**

| Block | What it does |
|---|---|
| `rotate` | Rotate a list, here or in another totem, by k places |
| `swap` | Exchange two numbers, here or in other totems |
| `wake` | Arm a totem from the next tick |
| `park` | Park a totem from the next tick |
| `trade` | Exchange two lists, here or in other totems |
| `handover` | Exchange two lists this many ticks from now, hopping across on the beat |

**Totems**

| Block | What it does |
|---|---|
| `heard` | Did that totem play on the tick before this one |
| `since` | Ticks since that totem last played; a million if it has not |
| `below` | Does the totem this one stands on play now |
| `share` | Name values for every totem to use |

`clock` is the number of the current tick, starting at 0. `true` and `false` are also available.
