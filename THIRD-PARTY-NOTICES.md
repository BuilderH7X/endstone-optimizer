# Third-Party Notices

Endstone Optimizer is licensed under the Apache License, Version 2.0. This file records third-party software, libraries, research references, and derived designs incorporated into or acknowledged by this project.

---

## Chunkize (`ozorical/Chunkize`) — MIT License

Portions of Endstone Optimizer's native C++20 World Preparation subsystem (`include/optimizer/WorldPreparation.hpp`, `src/WorldPreparation.cpp`)—specifically the outward spiral ring planning algorithm, exclusion-zone trimming logic, and adaptive MSPT ticking-area governor design—are derived from **Chunkize v2.0.0**.

- **Repository:** https://github.com/ozorical/Chunkize
- **Pinned commit:** `15aa3b39076f1dfda2408cfdb0156698270747f6` (`v2.0.0`)
- **Author:** ozz (`ozorical`)
- **License:** MIT License
- **Integration note:** Endstone Optimizer contains an independent native C++20 port and extensions (atomic versioned progress storage, checked 64-bit coordinate math, explicit pause-cause preservation, policy-engine integration, disk-space budget guard, and Gate B persistence-state honesty). This integration does not imply endorsement by ozz or the Chunkize project.

**Thank you to ozz (`ozorical`)** for creating and open-sourcing Chunkize and sharing its clean spiral world-preparation and adaptive MSPT governor design with the Endstone community.

### Full MIT License Text

```text
MIT License

Copyright (c) 2026 ozz

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## Endstone SDK — Apache-2.0

- **Copyright:** The Endstone Project
- **License:** Apache-2.0
- **Reference:** https://github.com/EndstoneMC/endstone/blob/8504e04d2660d616a33fbe0730419e357f27d840/LICENSE
- Supported SDK profiles: `0.11.17` (`8504e04d2660d616a33fbe0730419e357f27d840`) and `0.11.18` (`d90d27a2add4991c5fd24c6440bf80f3bedc92e5`).

## nlohmann/json — MIT

- **Copyright:** Niels Lohmann and contributors
- **License:** MIT License
- **Reference:** https://github.com/nlohmann/json/blob/55f93686c01528224f448c19128836e7df245f72/LICENSE.MIT

## expected-lite — Boost Software License 1.0

- **Copyright:** Martin Moene and contributors
- **License:** Boost Software License 1.0
- **Reference:** https://github.com/martinmoene/expected-lite/blob/182165b584dad130afaf4bcd25b8629799baea38/LICENSE.txt

## Optional Runtime & Research References

- Optional benchmark runtime tools: Endstone (Apache-2.0) and psutil (BSD-3-Clause).
- Minecraft Bedrock Dedicated Server is distributed separately by Mojang/Microsoft.
- Spark 0.6.3 (GPL-3.0) is an optional independently installed profiler. The analyzer reads its published format and does not include Spark source or binaries.
- LeviOptimize and BedPerf are research references only. Their code is not included.
