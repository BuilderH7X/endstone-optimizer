"""Run operating comparisons sequentially on the same reference host."""
import argparse
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("group", choices=("threads", "packs", "source", "terrain", "memory", "values", "advisor", "overhead"))
parser.add_argument("--runtime", type=Path, required=True)
parser.add_argument("--out", type=Path, required=True)
parser.add_argument("--tool", type=Path)
parser.add_argument("--plugin", type=Path)
parser.add_argument("--previous-plugin", type=Path)
parser.add_argument("--template", type=Path)
args = parser.parse_args()
args.out.mkdir(parents=True, exist_ok=False)
port = 38000


def trial(name, *options):
    global port
    command = [sys.executable, str(Path(__file__).with_name("run.py")), "--runtime", str(args.runtime),
               "--out", str(args.out / name), "--port", str(port), "--repeats", "1",
               "--interval", "1", "--extended"]
    subprocess.run([*command, *(str(item) for item in options)], check=True)
    port += 2


def order(first, second, pair):
    return (first, second) if pair % 2 else (second, first)


if args.group == "threads":
    for pair in range(1, 4):
        settings = (1, 2, 3, 4, 6, 8, 12, 0)
        for setting in settings if pair % 2 else reversed(settings):
            trial(f"{pair}-{setting}", "--scenario", "world-chunk-ramp", "--variants", "B",
                  "--bds-max-threads", setting, "--warmup", 5, "--duration", 30)
elif args.group == "packs":
    if args.tool is None:
        parser.error("The pack comparison requires --tool")
    for pair in range(1, 4):
        for mode in order("loose", "archived", pair):
            extra = ("--official-pack-tool", args.tool) if mode == "archived" else ()
            trial(f"{pair}-{mode}", "--scenario", "script-dimension", "--variants", "B",
                  "--packs", 5, "--weight", 30, "--fixed-work", "--work-ticks", 90,
                  "--warmup", 8, "--duration", 30, *extra)
elif args.group == "source":
    for packs in (1, 5, 10, 20, 50):
        for pair in range(1, 4 if packs == 50 else 2):
            for mode in order("dimension-repeated", "dimension-reused", pair):
                trial(f"{packs}-{pair}-{mode}", "--scenario", mode, "--variants", "B",
                      "--packs", packs, "--weight", 64, "--work-ticks", 140, "--warmup", 8, "--duration", 35)
elif args.group == "values":
    for pair in range(1, 4):
        for mode in order("json-repeated", "json-reused", pair):
            trial(f"{pair}-{mode}", "--scenario", mode, "--variants", "B", "--packs", 1,
                  "--warmup", 8, "--duration", 30, "--work-ticks", 140)
elif args.group == "overhead":
    if args.plugin is None or args.previous_plugin is None:
        parser.error("The overhead comparison requires --plugin and --previous-plugin")
    modes = (
        ("bare", "A", ()),
        ("stock", "B", ()),
        ("disabled", "D", ("--monitoring-off",)),
        ("monitoring", "D", ("--no-recording",)),
        ("recording", "D", ()),
        ("diagnostics", "D", ("--entity-analysis", "--incidents", "--adaptive")),
        ("previous", "D", ()),
    )
    for pair in range(1, 4):
        for mode, variant, extra in modes if pair % 2 else reversed(modes):
            plugin = args.previous_plugin if mode == "previous" else args.plugin
            trial(f"{pair}-{mode}", "--scenario", "script-mixed", "--variants", variant,
                  "--plugin", plugin, "--packs", 10, "--warmup", 10, "--duration", 45, *extra)
elif args.group == "advisor":
    if args.plugin is None:
        parser.error("The advisor comparison requires --plugin")
    for pair in range(1, 4):
        for mode in order("monitoring", "advisor", pair):
            extra = ("--advisor-interval", 10) if mode == "advisor" else ()
            trial(f"{pair}-{mode}", "--scenario", "script-mixed", "--variants", "D",
                  "--plugin", args.plugin, "--packs", 10, "--warmup", 65, "--duration", 45, *extra)
elif args.group == "terrain":
    if args.template is None:
        parser.error("The terrain comparison requires --template from a completed stock route")
    for pair in range(1, 4):
        for mode in order("fresh", "prepared", pair):
            scenario = "world-chunk-ramp" if mode == "fresh" else "world-chunk-reload"
            extra = ("--world-template", args.template) if mode == "prepared" else ()
            trial(f"{pair}-{mode}", "--scenario", scenario, "--variants", "B",
                  "--bds-max-threads", 0, "--warmup", 5, "--duration", 25, *extra)
else:
    if args.plugin is None:
        parser.error("The memory comparison requires --plugin")
    for scenario in ("script-mixed", "world-mixed-cycle"):
        for mode, variant in (("bare", "A"), ("stock", "B"), ("disabled", "D"), ("enabled", "D")):
            extra = ("--monitoring-off",) if mode == "disabled" else ()
            trial(f"{scenario}-{mode}", "--scenario", scenario, "--variants", variant,
                  "--plugin", args.plugin, "--packs", 10, "--warmup", 10, "--duration", 90, *extra)
