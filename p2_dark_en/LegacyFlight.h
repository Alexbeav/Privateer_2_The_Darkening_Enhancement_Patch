#pragma once
// Compatibility only for strafe packs from builds 64 and 65. New packs
// supply the program as flight.p2s in their own archive.
static const char legacy_flight[] = R"p2(flight 1
# Change this file in the mod, then restart the game.
# Keep diagonal input the same speed as a single direction.
length = sqrt(x*x + y*y)
unit = max(1, length)
speed = min(strength * top, limit)
redirect = boost * burning * (length > 0) * (demand > top)
goal = choose(redirect, min(strength * demand, limit), speed)
dx = x * goal / unit - last_x
dy = y * goal / unit - last_y
# Steer boosted turns and release as one vector, with a faster response.
rate = 1 / max(1, ramp * hz)
current = sqrt(last_x * last_x + last_y * last_y)
fast = boost * max(goal > speed, current > speed * 1.00001)
step = min(1, 4 * rate) * max(goal, current)
distance = sqrt(dx*dx + dy*dy)
part = min(1, step / max(0.000001, distance))
ordinary = speed * rate
out_x = last_x + choose(fast, dx * part, max(-ordinary, min(ordinary, dx)))
out_y = last_y + choose(fast, dy * part, max(-ordinary, min(ordinary, dy)))
)p2";
