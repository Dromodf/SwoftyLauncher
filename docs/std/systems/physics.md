---
title: Physics materials and props
description: The game's physics material records by code, the loose barrier props' activation impulse, ropes and chain joints, and the car collision effects' thresholds.
---

# Physics materials and props

`swofty/systems/physics.hpp` tunes what the game's physics reads when cars meet the track's furniture: the physics material records, the loose barrier props and the collision effects. It is experimental, and each part stays unavailable until its knowledge-base rows have independent verify rows (see [Status](#status)). Every call is safe from any thread; a value is a plain store the game reads on its next use.

## Materials

```cpp
#include <swofty/systems/physics.hpp>

namespace ph = swofty::physics;

ph::set(ph::material("SCON"), ph::MaterialField::restitution, 0.15f);
auto friction = ph::get(ph::material("SCON"), ph::MaterialField::friction);
ph::reset(ph::material("SCON"));
```

The game parses one library of physics materials, each a four-character code (`ASPH`, `SCON`, `SMET`, `TYRW`, `CARB`, `CARW` ...) and these fields:

| `MaterialField` | Range | What |
|---|---|---|
| `restitution` | 0 to 1 | bounce |
| `friction` | 0 to 10 | |
| `cfm` | 0 to 1 | constraint force mixing: how far a contact may give |
| `correction_velocity` | 0 to 100 | the most speed (m/s) the solver uses to push bodies apart |
| `min_bounce_velocity` | 0 to 100 | the slowest approach (m/s) that bounces |
| `soft_k_min`, `soft_s_min` | 0 to 1e7 | contact stiffness and damping at low speed |
| `soft_k_max`, `soft_s_max` | 0 to 1e7 | the same at `speed_for_max_softness` and above |
| `speed_for_max_softness` | 0 to 500 | m/s |

A contact takes the geometric mean of its two materials' fields, so softness reaches a contact only when both sides have it: soft barriers also need soft car materials (`CARB`, `CARW`).

The game's pair cache recomputes softness only when a side has `soft_k_min` or `soft_s_min` above zero; otherwise a contact keeps the softness of the pair before it. `set` refuses (`Result::invalid`) a write that would leave any softness field above zero on a record whose two minimums are zero, so set `soft_k_min` or `soft_s_min` first and clear them last. Once an addon has written softness, the core recomputes the softness of every pair neither side gates.

`reset` puts back the values the record had before the first write. Before the game has parsed its materials, calls answer `Result::late`; an unknown code reads empty and writes `Result::invalid`.

## Loose barrier props

```cpp
ph::set(ph::Prop::tecpro, ph::BreakableField::activation_impulse, 1200.0f);
ph::set(ph::Prop::tyre_wall, ph::BreakableField::rope_length, 1.6f);
ph::set(ph::Prop::tecpro, ph::BreakableField::chain_linear_scale, 2.0f);
```

TecPro blocks and tyre walls are breakable props: each piece stands still until a contact's impulse passes its activation impulse, then comes loose on a rope from where it stood, and TecPro blocks stay chained to their neighbours.

| `BreakableField` | Stock | Range | Applied |
|---|---|---|---|
| `activation_impulse` | 200 | 1 to 1e6 | as a prop loads |
| `rope_length` | 0.3 m TecPro, 1.0 m tyre walls | 0.05 to 10 | as a piece comes loose |
| `chain_linear_scale` | 1 | 0.1 to 10 | TecPro only, as the chain is built: the joints' travel |
| `chain_angular_scale` | 1 | 0.1 to 10 | the joints' rotation and twist limits |
| `chain_stiffness_scale` | 1 | 0.1 to 10 | the joints' rotation and twist stiffness |

0 puts the stock value back. A value only reaches pieces built or coming loose after it is set, so set them before the session loads.

## Collision effects

```cpp
ph::set(ph::CollisionVfx::scrape_speed, 2.0f);
ph::set(ph::CollisionVfx::impact_cooldown, 0.25f);
```

`scrape_speed` (0 to 100 m/s) is the slide speed a contact needs to show the scrape effect, and `impact_cooldown` (0 to 10 s) the time between one car's impact effects. They are written to the game's collision effects manager when set, and answer `Result::late` with no car on track. The game may write them again when it builds the cars, so set them again on `car.built`.

## Status

| Part | Needs |
|---|---|
| Materials | `Ne_PhysMaterial_CombinePair` and the material library's location at L2 with an independent agree |
| Ropes | `site_Game_Breakable_RopeJointCreate_A` and `_B` at L2 with an independent agree |
| Chains | `site_Game_Breakable_ChainJointCreate` and the joint descriptor's limits at L2 with an independent agree |
| Activation impulse | `Game_Breakable_ParseActivation`'s prototype and an independent agree |
| Collision effects | `Car_CollisionVfx_OnContact` and the manager's two thresholds at L2 with an independent agree |

Until then `physics::available()` is false and every call answers `Result::unavailable`. The core's log names what each part still needs in a `[physics] ... off: needs ...` line at boot.
