# Entity collision research

Occupancy groups loaded actor origins into 16-block horizontal cells. The report publishes aggregate occupancy and peak population while omitting cell coordinates. It cannot observe collision pairs, actor bounds, solver ordering, pushes or block contacts. Dense and distributed fixture scenarios provide contrasting candidate populations for further profiling.

A production broad-phase replacement needs attributable cost, exact bounding-box and filtering rules, reference ordering and movement or knockback traces. Passive mobs, different-size entities, dropped items, projectiles and client-driven collision groups require separate validation. A limit on collisions or skipping pairs without proof of equivalence changes gameplay. No collision interception is shipped.
