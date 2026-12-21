"""Create and validate an exact, cross-platform native release archive."""
import argparse
import hashlib
from pathlib import Path
import stat
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

PLATFORMS = {
    "windows-x64": ("endstone_optimizer.dll", "optimizer-tools.exe"),
    "linux-x86-64": ("endstone_optimizer.so", "optimizer-tools"),
}
DOCUMENTS = ("LICENSE", "THIRD-PARTY-NOTICES.txt", "ENDSTONE-LICENSE.txt", "JSON-LICENSE.txt",
             "EXPECTED-LITE-LICENSE.txt", "INSTALL.md", "config.example.json", "icon-256.png")
CANDIDATE_DOCUMENTS = ("BUILD.json", "RELEASE-NOTES.md", "BENCHMARKS.md",
                       "acceleration-stage-1.md", "chunk-api-proposal.md")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify(archive, platform, destination=None, candidate=False):
    binaries = PLATFORMS[platform]
    members = (*binaries, *DOCUMENTS, *(CANDIDATE_DOCUMENTS if candidate else ()))
    expected = {*members, "SHA256SUMS"}
    with ZipFile(archive) as package:
        entries = package.infolist()
        if len(entries) != len(expected) or set(package.namelist()) != expected:
            raise ValueError(f"Unexpected members in {archive.name}")
        for entry in entries:
            mode = entry.external_attr >> 16
            if not stat.S_ISREG(mode) or not 0 < entry.file_size <= 32 * 1024 * 1024:
                raise ValueError(f"Invalid file in {archive.name}: {entry.filename}")
        payload = {name: package.read(name) for name in expected}
        sums = "".join(f"{digest(payload[name])}  {name}\n" for name in (members if candidate else binaries))
        if payload["SHA256SUMS"] != sums.encode("ascii"):
            raise ValueError(f"Invalid checksums in {archive.name}")
        if platform == "linux-x86-64" and not package.getinfo(binaries[1]).external_attr & (0o100 << 16):
            raise ValueError("Linux optimizer-tools must be executable")
        if destination is not None:
            destination.mkdir(parents=True, exist_ok=False)
            for entry in entries:
                path = destination / entry.filename
                path.write_bytes(payload[entry.filename])
                path.chmod((entry.external_attr >> 16) & 0o777)
    print(f"{digest(archive.read_bytes())}  {archive.name}")


def build(platform, dist, archive, candidate=False):
    binaries = PLATFORMS[platform]
    members = (*binaries, *DOCUMENTS, *(CANDIDATE_DOCUMENTS if candidate else ()))
    files = {name: (dist / name).read_bytes() for name in members}
    files["SHA256SUMS"] = "".join(f"{digest(files[name])}  {name}\n" for name in
                                 (members if candidate else binaries)).encode("ascii")
    archive.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(archive, "x", compression=ZIP_DEFLATED, compresslevel=9) as package:
        for name, data in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            executable = platform == "linux-x86-64" and name == binaries[1]
            entry.external_attr = (stat.S_IFREG | (0o755 if executable else 0o644)) << 16
            package.writestr(entry, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    verify(archive, platform, candidate=candidate)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=PLATFORMS)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--candidate", action="store_true", help="Verify every preview payload file")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--from-dist", type=Path)
    mode.add_argument("--extract", type=Path)
    args = parser.parse_args()
    if args.from_dist is not None:
        build(args.platform, args.from_dist, args.archive, args.candidate)
    else:
        verify(args.archive, args.platform, args.extract, args.candidate)


if __name__ == "__main__":
    main()
