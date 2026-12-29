# Totems

A live-coding instrument played by moving nested coloured blocks, with sound from SuperCollider.

![Totems](docs/img/first-gesture.png)

![The acid demo playing, with two lists trading places](docs/img/acid-demo.png)

You need Qt 6.5 or later, CMake 3.25 or later, Ninja and a C++20 compiler. For sound, install [SuperCollider](https://supercollider.github.io). Without it Totems runs as a silent simulation.

~~~sh
CMAKE_PREFIX_PATH=~/Qt/6.8.3 ./build.sh dev
~~~

~~~sh
open build/dev/Totems.app
~~~

- [Playing Totems](docs/guide.md)
- [Adding an instrument](docs/instruments.md)
- [Building, tests and what has been verified](BUILDING.md)
- [Third-party licences](docs/licences.md)
