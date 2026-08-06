#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// NULL when unknown.
const char *flightdb_aircraft_name(const char *icao_type);

// Matches the three-letter callsign prefix. NULL when unknown.
const char *flightdb_airline_name(const char *callsign);

#ifdef __cplusplus
}
#endif
