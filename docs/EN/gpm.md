# `gpm` Package Manager (Grass Package Manager, v5.0)

`gpm` is the official cross-platform package manager and project build tool for the GrassGreen v5.0 programming language.

---

## Core Commands

### 1. Initialize a New Project
```bash
gpm init my_project
```
Scaffolds a standard project layout:
- `grass.cfg` — project configuration with entry point and dependency list.
- `src/main.grass` — default program entry point template.
- `libs/` — directory for installed dependencies.
- `build/` — output directory for compiled binaries.

### 2. Build and Run
- `gpm build` — reads `grass.cfg` and compiles the project into an executable.
- `gpm run` — builds and runs the active project.

### 3. Create a New Library Package
```bash
gpm create my_lib
```
Creates a publishable library layout:
- `package.json` — package metadata (name, version, author, entry point).
- `my_lib.grass` — module source code.
- `README.md` — library documentation.

### 4. Generate a Registry Index
```bash
gpm publish-index ./packages
```
Scans packages in the target directory and emits an `index.json` suitable for static hosting (e.g. GitHub Pages).

### 5. Install Packages
```bash
gpm install my_lib
```
Downloads the package into `libs/` and registers it in `grass.cfg`.
