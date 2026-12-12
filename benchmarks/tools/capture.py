"""Local-only profiler control for an isolated server owned by the harness."""
from contextlib import contextmanager
import os
from pathlib import Path
import shutil
import time

from profiles import LIMIT


def spark_enabled(variant):
    return variant in ("E", "G")


def script_enabled(variant):
    return variant in ("F", "G")


def stage_spark(plugin, destination):
    folder = destination / "plugins/spark"
    folder.mkdir(parents=True)
    shutil.copy2(plugin, folder.parent / plugin.name)
    (folder / "config.toml").write_text(
        "backgroundProfiler = false\nallocationRateMetrics = false\nautoProfiler = false\n", encoding="utf-8")


def safe_export(source, roots, suffix, since):
    resolved = source.resolve(strict=True)
    if source.absolute() != resolved or not any(resolved.is_relative_to(root.resolve()) for root in roots):
        raise ValueError("Profiler export outside expected provider directories")
    stat = resolved.stat()
    if not resolved.is_file() or resolved.suffix != suffix or stat.st_size > LIMIT or stat.st_mtime < since - 2:
        raise ValueError("Profiler export has an invalid size, extension or age")
    return resolved


def local_script_profile(folder, reported_path, since):
    source = Path(reported_path)
    if not source.is_absolute():
        source = folder / source
    roots = [folder]
    if os.name == "nt" and os.environ.get("APPDATA"):
        roots.append(Path(os.environ["APPDATA"]) / "Minecraft Bedrock Server/logs/profiles")
    if os.name == "posix":
        app_data = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
        roots += [app_data / "Minecraft Bedrock Server/logs/profiles",
                  app_data / "Mojang/Minecraft Bedrock Server/logs/profiles"]
    try:
        return safe_export(source, roots, ".cpuprofile", since)
    except ValueError as error:
        parents = source.parts[-5:-1]
        if os.environ.get("GITHUB_ACTIONS") == "true":
            raise ValueError(f"{error}; Linux capture directory suffix {parents!r}") from error
        raise


@contextmanager
def capture(server, folder, directory, variant, options):
    active = []
    captures = []
    started = time.time()
    try:
        if spark_enabled(variant):
            command = "spark profiler start --save-to-file"
            interval = options.allocation_interval if options.allocations else options.spark_interval
            command += f" --interval {interval} --timeout {max(11, options.duration + 15)}"
            if options.allocations:
                command += " --alloc"
            elif options.workers:
                command += " --thread * --not-combined"
            if options.slow_tick_ms:
                command += f" --only-ticks-over {options.slow_tick_ms}"
            server.request(command, r"Profiler is now running", timeout=20)
            active.append("spark")
        if script_enabled(variant):
            server.request("script profiler start", r"Profiler started", timeout=20)
            active.append("script")
        yield captures
    finally:
        errors = []
        for profile in reversed(active):
            try:
                if profile == "spark":
                    root = folder / "plugins/spark/profiles"
                    result = server.request("spark profiler stop --save-to-file",
                                            r"Saved to .*[\\/](profile-[\w-]+\.sparkprofile)", timeout=30)
                    path = safe_export(root / result[1], [root], ".sparkprofile", started)
                else:
                    result = server.request("script profiler stop",
                                            r"Profile saved to '([^'\r\n]+\.cpuprofile)'", timeout=25)
                    path = local_script_profile(folder, result[1], started)
                exports = directory / "profiles"
                exports.mkdir(exist_ok=True)
                shutil.copy2(path, exports / path.name)
                captures.append({"provider": profile, "file": path.name, "bytes": path.stat().st_size,
                                 "clock": "UTC export mtime; capture alignment approximate",
                                 "export_utc_ns": path.stat().st_mtime_ns})
            except (RuntimeError, OSError, ValueError) as error:
                errors.append(f"{profile}: {error}")
        if errors:
            raise RuntimeError("Profiler cleanup or local export failed: " + "; ".join(errors))
