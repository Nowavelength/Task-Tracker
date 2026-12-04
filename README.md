# Task Tracker

A small C++ and Qt Widgets overlay for keeping a task list visible on KDE Plasma Wayland. It opens into a scrollable list with task details and collapses into a strip of progress indicators. Tasks, Markdown descriptions, and checklists are saved locally.

![The native task list and detail panel with demo tasks](docs/app-preview.png)

## From Figma to the desktop

I sketched the list, the detail controls, and the collapsed state in Figma. The compact strip keeps progress visible when the list is tucked away, while the separate detail panel leaves the list readable during edits.

![Annotated first-iteration Figma layout showing the list, detail panel, and control labels](docs/design/annotated-layout.png)

- [Compact strip study](docs/design/compact-view.png) shows how the progress rings become a row of dots.
- [Original glass settings](docs/design/glass-settings.png) records the frost, lighting, and refraction settings used as a starting point. In the app, the KWin effect samples the live desktop and softens highlights gently so bright content still comes through.
- The description and checklist grow from the pointer, with their contents scaling inside the glass. The checkmark morphs into an X when deletion is armed, and the task is removed after confirmation.

## Build and run

Requires CMake 3.21+, a C++20 compiler, Qt 6.5+ Widgets and D-Bus, KDE Frameworks 6 KWindowSystem, and LayerShellQt 6.6+ development files. Install Qt’s SVG image plugin at runtime. The design uses Cottorway Typeface and Clash Display if installed.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/task-tracker
```

Click a task to open its details. Hover a task with a description, then move into the text to scroll it. The yellow dot collapses the list, and hovering over the strip previews it again. Launching the executable again brings the existing tracker forward.

### Optional live glass

The standard app uses compositor blur when available. For live refraction, the native effect in this release targets KWin 6.7.5 and Qt 6.10+.

```sh
cmake -S kwin-glass -B build-glass -DCMAKE_BUILD_TYPE=Release
cmake --build build-glass
cp glass-setup/setup-glass build-glass/kwin/effects/plugins/
./build-glass/kwin/effects/plugins/setup-glass
```

The installer uses your user account and enables the effect for your next Plasma sign-in. Run the same script with `--remove` to remove it.
