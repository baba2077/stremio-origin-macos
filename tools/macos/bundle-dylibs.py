#!/usr/bin/env python3
"""Bundle non-system dylibs into an app bundle's Contents/Frameworks directory."""

import os
import shutil
import subprocess
import sys


def otool_id(path):
    out = subprocess.check_output(["otool", "-D", path], text=True)
    lines = [ln.strip() for ln in out.splitlines()[1:] if ln.strip()]
    return lines[0] if lines else None


def otool_deps(path):
    own_id = otool_id(path) if path.endswith(".dylib") else None
    out = subprocess.check_output(["otool", "-L", path], text=True)
    deps = []
    skipped_id = False
    for ln in out.splitlines()[1:]:
        s = ln.strip()
        if not s:
            continue
        dep = s.split(" (", 1)[0]
        if own_id and not skipped_id and dep == own_id:
            skipped_id = True
            continue
        deps.append(dep)
    return deps


def otool_rpaths(path):
    out = subprocess.check_output(["otool", "-l", path], text=True)
    rpaths = []
    lines = out.splitlines()
    for i, ln in enumerate(lines):
        if "cmd LC_RPATH" in ln:
            for j in range(i + 1, min(i + 6, len(lines))):
                s = lines[j].strip()
                if s.startswith("path "):
                    rpaths.append(s[5:].split(" (offset", 1)[0])
                    break
    return rpaths


def lower_minos(path, target="12.0"):
    out = subprocess.check_output(["otool", "-l", path], text=True)
    lines = out.splitlines()
    minos = None
    sdk = "12.0"
    for i, ln in enumerate(lines):
        if "cmd LC_BUILD_VERSION" in ln:
            for j in range(i + 1, min(i + 8, len(lines))):
                s = lines[j].strip()
                if s.startswith("minos "):
                    minos = s.split()[1]
                elif s.startswith("sdk "):
                    sdk = s.split()[1]
            break
    if not minos:
        return
    parts = [int(x) for x in minos.split(".")[:2]]
    if tuple(parts) > (12, 0):
        os.chmod(path, 0o755)
        subprocess.check_call([
            "vtool", "-set-build-version", "macos", target, sdk,
            "-replace", "-output", path, path
        ])


def is_system_dep(dep):
    return dep.startswith("/System/") or dep.startswith("/usr/lib/")


def resolve_dep(owner_path, dep, fw_dir):
    if is_system_dep(dep):
        return None
    owner_dir = os.path.dirname(owner_path)
    if dep.startswith("@executable_path/"):
        cand = os.path.normpath(os.path.join(os.path.dirname(fw_dir), "MacOS", dep[17:]))
        if os.path.exists(cand):
            return os.path.realpath(cand)
    elif dep.startswith("@loader_path/"):
        cand = os.path.normpath(os.path.join(owner_dir, dep[13:]))
        if os.path.exists(cand):
            return os.path.realpath(cand)
    elif dep.startswith("@rpath/"):
        rel = dep[7:]
        search = []
        for rp in otool_rpaths(owner_path):
            if rp.startswith("@loader_path"):
                rp = os.path.normpath(os.path.join(owner_dir, rp[len("@loader_path"):].lstrip("/")))
            elif rp.startswith("@executable_path"):
                rp = os.path.normpath(os.path.join(os.path.dirname(fw_dir), "MacOS", rp[len("@executable_path"):].lstrip("/")))
            search.append(rp)
        search.extend([owner_dir, fw_dir, "/opt/homebrew/lib", "/usr/local/lib"])
        for base in search:
            cand = os.path.join(base, rel)
            if os.path.exists(cand):
                return os.path.realpath(cand)
    elif os.path.exists(dep):
        return os.path.realpath(dep)
    raise RuntimeError(f"Unresolved dependency '{dep}' referenced by {owner_path}")


def main():
    if len(sys.argv) < 2:
        print(f"usage: {sys.argv[0]} <App.app> [extra.dylib ...]", file=sys.stderr)
        sys.exit(2)

    app_dir = os.path.abspath(sys.argv[1])
    macos_dir = os.path.join(app_dir, "Contents", "MacOS")
    fw_dir = os.path.join(app_dir, "Contents", "Frameworks")
    os.makedirs(fw_dir, exist_ok=True)

    # Track realpath -> filename inside Contents/Frameworks, plus existing files
    copied = {}
    in_fw_names = set()
    queue = []
    queued = set()

    def enqueue(p):
        ap = os.path.abspath(p)
        if ap not in queued and os.path.isfile(ap) and not os.path.islink(ap):
            queued.add(ap)
            queue.append(ap)

    for name in sorted(os.listdir(fw_dir)):
        p = os.path.join(fw_dir, name)
        in_fw_names.add(name)
        if os.path.isfile(p) and not os.path.islink(p):
            copied[os.path.realpath(p)] = name
            enqueue(p)

    for extra in sys.argv[2:]:
        rp = os.path.realpath(extra)
        if not os.path.isfile(rp):
            raise RuntimeError(f"Missing extra dylib: {extra}")
        dst_name = os.path.basename(extra)
        dst_path = os.path.join(fw_dir, dst_name)
        if not os.path.exists(dst_path):
            shutil.copy2(rp, dst_path)
            os.chmod(dst_path, 0o755)
        copied[rp] = dst_name
        in_fw_names.add(dst_name)
        enqueue(dst_path)

    for name in sorted(os.listdir(macos_dir)):
        p = os.path.join(macos_dir, name)
        if os.path.isfile(p) and not os.path.islink(p):
            # Ignore resources if any; binaries in MacOS/ are Mach-O
            enqueue(p)

    rewrites = {}  # owner_path -> [(old_dep, new_ref)]
    while queue:
        owner = queue.pop(0)
        in_macos = os.path.dirname(owner) == macos_dir
        changes = []
        for dep in otool_deps(owner):
            rp = resolve_dep(owner, dep, fw_dir)
            if rp is None:
                continue
            # If dependency already lives inside MacOS/ (e.g. libsbdts.dylib), leave it
            if os.path.dirname(rp) == macos_dir:
                continue
            if rp not in copied:
                dst_name = os.path.basename(rp)
                if dst_name in in_fw_names and os.path.exists(os.path.join(fw_dir, dst_name)):
                    # Already present under different path check
                    dst_name = os.path.basename(rp)
                dst_path = os.path.join(fw_dir, dst_name)
                if not os.path.exists(dst_path):
                    shutil.copy2(rp, dst_path)
                    os.chmod(dst_path, 0o755)
                copied[rp] = dst_name
                in_fw_names.add(dst_name)
                enqueue(dst_path)
            else:
                dst_name = copied[rp]

            # Preserve SDL's @rpath/libSDL2-2.0.0.dylib & libSDL3 linkage set by build.sh
            if dep.startswith("@rpath/libSDL"):
                continue

            prefix = "@loader_path/../Frameworks/" if in_macos else "@loader_path/"
            new_ref = prefix + dst_name
            if dep != new_ref:
                changes.append((dep, new_ref))
        if changes:
            rewrites[owner] = changes

    preserve_ids = {"libSDL2-2.0.0.dylib", "libSDL3.0.dylib"}
    for name in sorted(os.listdir(fw_dir)):
        p = os.path.join(fw_dir, name)
        if os.path.islink(p) or not name.endswith(".dylib") or name in preserve_ids:
            continue
        os.chmod(p, 0o755)
        subprocess.check_call(["install_name_tool", "-id", f"@loader_path/{name}", p])

    for owner, changes in rewrites.items():
        os.chmod(owner, 0o755)
        cmd = ["install_name_tool"]
        for old_dep, new_ref in changes:
            cmd.extend(["-change", old_dep, new_ref])
        cmd.append(owner)
        subprocess.check_call(cmd)

    # Lower LC_BUILD_VERSION minos > 12.0 (e.g. 27.x Homebrew dylibs) so older macOS dyld loads them
    for name in sorted(os.listdir(fw_dir)):
        p = os.path.join(fw_dir, name)
        if os.path.isfile(p) and not os.path.islink(p) and name.endswith(".dylib"):
            lower_minos(p)
    sbdts = os.path.join(macos_dir, "libsbdts.dylib")
    if os.path.isfile(sbdts) and not os.path.islink(sbdts):
        lower_minos(sbdts)

    # Strict post-check: verify no Homebrew / /usr/local paths remain and all @loader_path refs exist
    check_files = []
    for d in (macos_dir, fw_dir):
        for name in sorted(os.listdir(d)):
            p = os.path.join(d, name)
            if os.path.isfile(p) and not os.path.islink(p):
                check_files.append(p)

    for p in check_files:
        for dep in otool_deps(p):
            if dep.startswith("/opt/homebrew/") or dep.startswith("/usr/local/"):
                raise RuntimeError(f"Unbundled path remaining in {p}: {dep}")
            if dep.startswith("@loader_path/"):
                target = os.path.normpath(os.path.join(os.path.dirname(p), dep[13:]))
                if not os.path.exists(target):
                    raise RuntimeError(f"Broken @loader_path target in {p}: {dep} -> {target}")

    total_bytes = sum(
        os.path.getsize(os.path.join(fw_dir, n))
        for n in os.listdir(fw_dir)
        if os.path.isfile(os.path.join(fw_dir, n)) and not os.path.islink(os.path.join(fw_dir, n))
    )
    fw_count = sum(
        1 for n in os.listdir(fw_dir)
        if os.path.isfile(os.path.join(fw_dir, n)) and not os.path.islink(os.path.join(fw_dir, n))
    )
    print(f"   bundled {fw_count} frameworks ({total_bytes / (1024 * 1024):.1f} MB)")


if __name__ == "__main__":
    main()
