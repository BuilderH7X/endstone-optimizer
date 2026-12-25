"use strict";

const repo = "https://github.com/BuilderH7X/endstone-optimizer";
const evidence = repo + "/blob/v0.9.0/docs/benchmarks/";
const cases = {
  workers: {
    category: "Stock BDS settings", title: "Time to 1,400 loaded chunks",
    method: "BDS 1.26.70.3, Endstone 0.11.17 · Ryzen 5 7600X · Median of three seeded chunk-ramp trials per setting. Lower is better.",
    rows: [["One worker", 17.03, "17.03 s"], ["Automatic", 4.05, "4.05 s"]],
    note: "This fixture tested a stock Bedrock setting. Optimizer created zero engine workers.",
    path: "phase9-core-scaling.md"
  },
  dimension: {
    category: "Modified add-on source", title: "Reuse a dimension reference",
    method: "BDS 1.26.70.3, Endstone 0.11.17 · Ryzen 5 7600X · Fifty fixtures, 448,000 verified operations per trial, three alternating pairs. Lower is better.",
    rows: [["Repeated lookup", 6.52, "6.52 MSPT"], ["Reference reused", 5.77, "5.77 MSPT"]],
    note: "Median sampled MSPT fell about 11.5% in this fixture. The add-on changed its own source and retained equivalent results.",
    path: "phase9-runtime-migration.md#reproduced-source-optimization"
  },
  serialization: {
    category: "Modified add-on source", title: "Serialize immutable data once",
    method: "BDS 1.26.70.3, Endstone 0.11.17 · Ryzen 5 7600X · Three alternating pairs with 6,720 calls and matching byte-level checksums. Lower is better.",
    rows: [["Repeated encode", 10.07, "10.07 MSPT"], ["Reuse the result", 8.10, "8.10 MSPT"]],
    note: "Median sampled MSPT fell about 19.6% in this fixture. Reuse was valid because the record and options stayed unchanged.",
    path: "phase9-runtime-migration.md#immutable-serialization-fixture"
  },
  exports: {
    category: "Optimizer internal memory", title: "Peak RSS while exporting 36,000 samples",
    method: "Standalone native exporter on hosted Ubuntu with Clang and libc++. Five alternating pairs with report-content parity. Lower is better.",
    rows: [["Baseline exporter", 99.42, "99.42 MiB"], ["Phase 7 exporter", 76.66, "76.66 MiB"]],
    note: "Peak RSS fell 22.9% inside the export fixture. The comparison measures the standalone exporter process.",
    path: "phase7-memory.md"
  },
  streaming: {
    category: "Optimizer internal memory", title: "Streaming CSV on the report worker",
    method: "Hosted Ubuntu 24.04, Clang 18 and libc++ · Five alternating 36,000-row exports per version. Lower is better.",
    rows: [["Phase 9 exporter", 76.83, "76.83 MiB"], ["Phase 10 exporter", 73.81, "73.81 MiB"]],
    note: "Median peak RSS was about 4% lower in the native exporter fixture with equivalent report contents.",
    path: null
  },
  stability: {
    category: "Headless stability", title: "Sustained workload and saved-world reopening",
    method: "Hosted Ubuntu 24.04 · BDS 1.26.70.3, Endstone 0.11.17 · Five mixed packs with cyclic world regions.",
    rows: [["Two-hour run", 2, "2 h"], ["Four-hour run", 4, "4 h"]],
    note: "Both candidate runs recorded a minimum sampled 20 TPS and reopened saved copies. The four-hour run completed 11.52 million operations with zero measured workload failures.",
    source: repo + "/blob/main/docs/benchmarks/phase10-results.md#endurance-and-saved-world-reopening"
  }
};

function renderBenchmark(result) {
  document.querySelector("#bench-category").textContent = result.category;
  document.querySelector("#bench-heading").textContent = result.title;
  document.querySelector("#bench-method").textContent = result.method;
  document.querySelector("#bench-note").textContent = result.note;
  document.querySelector("#bench-source").href = result.source ?? (result.path
    ? evidence + result.path
    : repo + "/blob/main/docs/phase10.md#report-export");
  const maximum = Math.max(...result.rows.map((row) => row[1]));
  const bars = document.querySelector("#bench-bars");
  bars.replaceChildren(...result.rows.map(([name, value, label], index) => {
    const row = document.createElement("div");
    row.className = index ? "chart-row emphasis" : "chart-row";
    const title = document.createElement("span");
    title.textContent = name;
    const track = document.createElement("div");
    track.className = "track";
    track.setAttribute("aria-hidden", "true");
    const fill = document.createElement("span");
    fill.className = "fill";
    fill.style.width = String(value / maximum * 100) + "%";
    const shown = document.createElement("strong");
    shown.textContent = label;
    track.append(fill);
    row.append(title, track, shown);
    return row;
  }));
}

const buttons = document.querySelectorAll("[data-case]");
for (const button of buttons) {
  button.addEventListener("click", () => {
    if (!Object.hasOwn(cases, button.dataset.case)) return;
    for (const other of buttons) other.setAttribute("aria-pressed", String(other === button));
    renderBenchmark(cases[button.dataset.case]);
  });
}

async function showStableDownloads() {
  try {
    const response = await fetch("https://api.github.com/repos/BuilderH7X/endstone-optimizer/releases/latest");
    if (!response.ok) return;
    const latest = await response.json();
    if (latest.draft || latest.prerelease || latest.tag_name !== "v1.1.0" || !Array.isArray(latest.assets)) return;
    const names = {
      "#windows-download": "endstone-optimizer-v1.1.0-windows-x64.zip",
      "#linux-download": "endstone-optimizer-v1.1.0-linux-x86-64.zip",
      "#checksums": "SHA256SUMS"
    };
    const links = Object.entries(names).map(([selector, name]) => {
      const url = repo + "/releases/download/v1.1.0/" + name;
      const published = latest.assets.some((asset) => asset.name === name && asset.browser_download_url === url);
      return { selector, url, published };
    });
    if (links.some((link) => !link.published)) return;
    for (const link of links) document.querySelector(link.selector).href = link.url;
    document.querySelector("#release-notes").href = repo + "/releases/tag/v1.1.0";
    document.querySelector("#release-status").textContent = "Available package · v1.1.0 stable";
  } catch {
    // Keep the published prerelease links on environments that block the GitHub API.
  }
}

showStableDownloads();
