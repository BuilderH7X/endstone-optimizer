#!/usr/bin/env bash
set -euo pipefail

destination="${1:?Specify the output directory}"
mkdir -p "$destination/assets"
cp website/{index.html,site.css,site.js} "$destination/"
if [[ "${2:-}" == acceleration ]]; then
  cp website/acceleration.html "$destination/index.html"
fi
cp branding/{icon.webp,icon-64.png,favicon.ico,project-banner.png} "$destination/assets/"
