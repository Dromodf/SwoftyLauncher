---
title: Contacts and impulses
description: Car-vs-world contacts as the game's contact modifier passes them to the solver, and impulses an addon adds to a car at the end of the physics step.
---

# Contacts and impulses

`swofty/systems/contacts.hpp` reads every contact between a car and anything that is not a car, and adds impulses to a car. It is experimental, and it stays unavailable until its knowledge-base rows have independent verify rows (see [Status](#status)).

## Contacts

```cpp
#include <swofty/systems/contacts.hpp>

namespace ct = swofty::contacts;

std::atomic<uint32_t> concrete_hits[32];

void on_contact(void *, const ct::WorldContact *c)
{
    if (c->material == ct::material("SCON") && c->car < 32)
        concrete_hits[c->car].fetch_add(1, std::memory_order_relaxed);
}

ct::Subscription sub = ct::on_world_contact("my.addon", &on_contact);
```

The game passes every contact that has a car's body (`CARB`) or wheel (`CARW`) on one side to its contact modifier, `Car_Contact_ModifyVehicle`, before its solver resolves it. The core reads the record where that function returns and calls each handler with:

| Field | What |
|---|---|
| `car`, `handle` | the car's vehicle id and its `CarLive` |
| `material` | the other side's physics material code: `SCON`, `SMET`, `TYRW`, `DRUB`, `CAR_` (a loose car part) ... |
| `part` | the car's own: `CARB` or `CARW` |
| `point`, `normal` | world space; the normal as the game passes it |
| `velocity` | the car's velocity at the point minus the other side's; static track counts as still |

A car-vs-car contact is not passed, nor one the game drops before its solver (a dropped loose piece, for example). At most eight handlers subscribe at once; `on_world_contact` returns an empty `Subscription` for a ninth, and destroying the `Subscription` unsubscribes.

A handler runs on the game's physics job threads, several at once, and a crash can bring thousands of contacts a second. Keep it leaf code: no locks, allocations, logging or settings reads. Keep per-car state in fixed arrays indexed by `car` and copy settings into atomics when they change.

## Impulses

```cpp
const float j[3] = {-800.0f, 0.0f, 0.0f};   // N s, world space
ct::add_impulse(c->car, c->handle, j, {c->point[0], c->point[1], c->point[2]});
```

`add_impulse` queues an impulse on the car's rigid body at a world point. The core applies it with the game's `Ne_PhysBody_ApplyImpulse` once the physics step that is running ends (`Ne_PhysUpdateStage_FinishStepNotifyBodies`), so the next step integrates it and no body is written while a step works on it. It is safe from any thread, a contact handler included.

- `Result::invalid`: a value that is not finite, or an impulse over 2e5 N s.
- `Result::refused`: 512 impulses already wait for the step's end.
- An impulse whose car has left its slot by the step's end, or whose point is more than 10 m from the car's centre of mass, is dropped.

## Status

| Part | Needs |
|---|---|
| Contacts | the contact record's colliders, material tags and point, and the body's centre of mass, at L2 with an independent agree (the exit site, the modifier's last-record slot, the record's flags and normal, and the collider, body and car chains have one) |
| Impulses | on: `Ne_PhysBody_ApplyImpulse`, `Ne_PhysUpdateStage_FinishStepNotifyBodies` and the body's centre-of-mass pointer and handle have independent agrees |

A part that is off answers `Result::unavailable`; `contacts::available()` is true once either part is on. The core's log names what each part still needs in a `[physics] ... off: needs ...` line at boot.
