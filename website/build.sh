#!/usr/bin/env bash
set -euo pipefail

destination="${1:?Specify the output directory}"
mkdir -p "$destination/assets"
cp website/{index.html,site.css,site.js} "$destination/"
cp branding/{icon.webp,icon-64.png,favicon.ico,project-banner.png} "$destination/assets/"
