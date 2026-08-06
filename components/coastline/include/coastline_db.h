#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float min_lat;
    float min_lon;
    float max_lat;
    float max_lon;
    uint32_t first_point;
    uint16_t point_count;
} coastline_chunk_t;

extern const float coastline_db_fine_points[];
extern const size_t coastline_db_fine_point_count;
extern const coastline_chunk_t coastline_db_fine_chunks[];
extern const size_t coastline_db_fine_chunk_count;

extern const float coastline_db_coarse_points[];
extern const size_t coastline_db_coarse_point_count;
extern const coastline_chunk_t coastline_db_coarse_chunks[];
extern const size_t coastline_db_coarse_chunk_count;

#ifdef __cplusplus
}
#endif
