# Region threading

The chunk event v1 witness observes loaded and discarded notifications on the game thread. That result supplies no region-owned tick interface. Routing entity or block work based solely on coordinates would ignore interactions across region neighbors, teleports, scripts, RNG, world saves and networking.

Consider independently owned data preparation first. A future region execution model needs enforceable ownership, deterministic transitions, a global synchronization policy and connected-player testing. [Phase 5 ownership proposal](parallel-gameplay-feasibility.md)
