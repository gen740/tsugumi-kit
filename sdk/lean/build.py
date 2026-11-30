"""Compile Lean 4 Card modules to C objects in dependency order."""

from collections import deque
import os
from pathlib import Path
import re
import subprocess
import sys

IMPORT_RE = re.compile(r"^\s*(?:public\s+|meta\s+)?import\s+([A-Za-z_][A-Za-z0-9_.]*)", re.MULTILINE)


def discover_modules(root: Path) -> dict[str, Path]:
    modules: dict[str, Path] = {}
    for path in sorted(root.rglob("*.lean")):
        if path.name.startswith("._"):
            continue
        rel = path.relative_to(root).with_suffix("")
        mod = ".".join(rel.parts)
        modules[mod] = path
    return modules


def topo_sort(modules: dict[str, Path]) -> list[str]:
    deps: dict[str, set[str]] = {mod: set() for mod in modules}
    rdeps: dict[str, list[str]] = {mod: [] for mod in modules}
    for mod, path in modules.items():
        text = path.read_text(encoding="utf-8")
        for match in IMPORT_RE.finditer(text):
            imp = match.group(1)
            if imp in modules and imp != mod:
                deps[mod].add(imp)
                rdeps[imp].append(mod)
    indeg = {mod: len(d) for mod, d in deps.items()}
    queue = deque(sorted(mod for mod, deg in indeg.items() if deg == 0))
    order: list[str] = []
    while queue:
        mod = queue.popleft()
        order.append(mod)
        for nxt in sorted(rdeps[mod]):
            indeg[nxt] -= 1
            if indeg[nxt] == 0:
                queue.append(nxt)
    if len(order) != len(modules):
        remaining = sorted(set(modules) - set(order))
        raise SystemExit(f"leanCard: cyclic module imports: {', '.join(remaining)}")
    return order


def main() -> None:
    if len(sys.argv) < 6:
        raise SystemExit("usage: build.py <lean_bin> <leanc_bin> <root_dir> <out_dir> <allow_sorry> [flags...]")
    lean_bin, leanc_bin, root_arg, out_arg, allow_sorry_arg, *extra_flags = sys.argv[1:]
    root = Path(root_arg).resolve()
    out = Path(out_arg).resolve()
    allow_sorry = allow_sorry_arg == "1"

    olean_dir = out / "olean"
    c_dir = out / "c"
    obj_dir = out / "obj"
    olean_dir.mkdir(parents=True, exist_ok=True)
    c_dir.mkdir(parents=True, exist_ok=True)
    obj_dir.mkdir(parents=True, exist_ok=True)

    modules = discover_modules(root)
    order = topo_sort(modules)

    env = os.environ.copy()
    existing_path = env.get("LEAN_PATH", "")
    env["LEAN_PATH"] = f"{olean_dir}:{existing_path}" if existing_path else str(olean_dir)

    objects: list[str] = []
    for mod in order:
        src = modules[mod]
        rel = mod.replace(".", "/")
        olean = olean_dir / f"{rel}.olean"
        c_file = c_dir / f"{rel}.c"
        obj_file = obj_dir / f"{rel}.o"
        olean.parent.mkdir(parents=True, exist_ok=True)
        c_file.parent.mkdir(parents=True, exist_ok=True)
        obj_file.parent.mkdir(parents=True, exist_ok=True)

        cmd = [lean_bin, f"--root={root}", "-c", str(c_file), "-o", str(olean), *extra_flags, str(src)]
        res = subprocess.run(cmd, cwd=root, env=env, capture_output=True, text=True)
        if res.stdout:
            sys.stdout.write(res.stdout)
        if res.stderr:
            sys.stderr.write(res.stderr)
        if res.returncode != 0:
            raise SystemExit(res.returncode)
        combined = res.stdout + "\n" + res.stderr
        if not allow_sorry and "declaration uses 'sorry'" in combined:
            raise SystemExit(f"leanCard: {mod} uses 'sorry' (set allowSorry = true to permit)")

        subprocess.run(
            [leanc_bin, "-c", "-O2", "-fPIC", str(c_file), "-o", str(obj_file)],
            check=True,
        )
        objects.append(str(obj_file))

    (out / "objects.txt").write_text("\n".join(objects) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
