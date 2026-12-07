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
| `damage_scale` | 0 to 100 | multiplies the body damage a car takes from a hit on this material (stock 1) |

Contacts point at the library's records, so a write reaches the next contact with that material, on every track. The core reaches the library through a car, so calls answer `Result::late` until a session has cars; a write lasts until the game quits or `reset`. After a write, the core clears the solver workers' cached material pairs at the end of the physics step, so a pair combined before the write does not keep its old values.

The game counts a hit on a static wall five times as hard as the same hit on a moving body (a loose TecPro block, a tyre stack piece), whatever `damage_scale` says.

A contact takes the geometric mean of its two materials' fields, so softness reaches a contact only when both sides have it: soft barriers also need soft car materials (`CARB`, `CARW`).

The game's pair cache recomputes softness only when a side has `soft_k_min` or `soft_s_min` above zero; otherwise a contact keeps the softness of the pair before it. `set` refuses (`Result::invalid`) a write that would leave any softness field above zero on a record whose two minimums are zero, so set `soft_k_min` or `soft_s_min` first and clear them last. Once an addon has written softness, the core recomputes the softness of every pair neither side gates.

`reset` puts back the values the record had before the first write. An unknown code reads empty and writes `Result::invalid`.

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

`scrape_speed` (0 to 100 m/s, stock 1.0) is the slide speed a contact needs to show the scrape effect, and `impact_cooldown` (0 to 10 s, stock 0.2) the time between one car's impact effects. They are written to the game's collision effects manager when set, and answer `Result::late` with no car on track. The game builds a new manager with the stock values as a session loads its cars, so set them on `car.built`.

## Status

| Part | Needs |
|---|---|
| Materials | the racing vehicles module's library pointer, the record array, that contacts use those records, and the solver workers' pair caches, each with an independent agree (`Ne_PhysMaterial_CombinePair` has one) |
| `damage_scale` | the MECHANICS extension entry and its damage field, with an independent agree |
| Ropes | on: `site_Game_Breakable_RopeJointCreate_A` and `_B` have independent agrees |
| Chains | the joint descriptor's limit and stiffness fields with an independent agree (`site_Game_Breakable_ChainJointCreate` has one) |
| Activation impulse | `Game_Breakable_ParseActivation`'s prototype |
| Collision effects | the racing vehicles module's manager pointer and the car's collision listener slots, with an independent agree (`Car_CollisionVfx_OnContact` has one) |

`physics::available()` is true once any part is on; a part that is off answers `Result::unavailable`. The core's log names what each part still needs in a `[physics] ... off: needs ...` line at boot.
