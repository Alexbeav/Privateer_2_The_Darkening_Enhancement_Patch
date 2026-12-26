#pragma once

// Nothing within the dead zone, then a smooth start from zero up to full travel at 1.
inline float Apply_Dead_Zone(float value, float dead_zone) {
    const float size = value < 0.0f ? -value : value;
    if (size <= dead_zone || dead_zone >= 1.0f)
        return 0.0f;
    const float moved = (size - dead_zone) / (1.0f - dead_zone);
    return value < 0.0f ? -moved : moved;
}

// As before: nothing within it, and full force at once beyond it.
inline float Cut_Dead_Zone(float value, float dead_zone) {
    return value <= dead_zone && value >= -dead_zone ? 0.0f : value;
}
