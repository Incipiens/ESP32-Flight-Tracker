#include "flightdb.h"
#include <ctype.h>
#include <string.h>

typedef struct { const char *code; const char *name; } lookup_t;

static const lookup_t aircraft[] = {
    {"A20N","Airbus A320neo"}, {"A21N","Airbus A321neo"},
    {"A319","Airbus A319"}, {"A320","Airbus A320"}, {"A321","Airbus A321"},
    {"A332","Airbus A330-200"}, {"A333","Airbus A330-300"},
    {"A339","Airbus A330-900neo"}, {"A343","Airbus A340-300"},
    {"A359","Airbus A350-900"}, {"A35K","Airbus A350-1000"},
    {"A388","Airbus A380-800"}, {"AT76","ATR 72-600"},
    {"B38M","Boeing 737 MAX 8"}, {"B39M","Boeing 737 MAX 9"},
    {"B733","Boeing 737-300"}, {"B734","Boeing 737-400"},
    {"B737","Boeing 737-700"}, {"B738","Boeing 737-800"},
    {"B739","Boeing 737-900"}, {"B744","Boeing 747-400"},
    {"B748","Boeing 747-8"}, {"B752","Boeing 757-200"},
    {"B763","Boeing 767-300"}, {"B772","Boeing 777-200"},
    {"B77W","Boeing 777-300ER"}, {"B788","Boeing 787-8"},
    {"B789","Boeing 787-9"}, {"B78X","Boeing 787-10"},
    {"BCS1","Airbus A220-100"}, {"BCS3","Airbus A220-300"},
    {"C172","Cessna 172"}, {"C208","Cessna 208 Caravan"},
    {"CRJ2","Bombardier CRJ200"}, {"CRJ9","Bombardier CRJ900"},
    {"DH8D","De Havilland Dash 8-400"}, {"E170","Embraer E170"},
    {"E190","Embraer E190"}, {"E195","Embraer E195"},
    {"E290","Embraer E190-E2"}, {"E295","Embraer E195-E2"},
    {"F16","General Dynamics F-16"}, {"F35","Lockheed Martin F-35"},
    {"GLF6","Gulfstream G650"}, {"H60","Sikorsky UH-60"},
    {"PC12","Pilatus PC-12"}, {"SR22","Cirrus SR22"},
};

static const lookup_t airlines[] = {
    {"AAL","American Airlines"}, {"ACA","Air Canada"}, {"AFR","Air France"},
    {"ASA","Alaska Airlines"}, {"BAW","British Airways"}, {"DAL","Delta Air Lines"},
    {"DLH","Lufthansa"}, {"EIN","Aer Lingus"}, {"EZY","easyJet"},
    {"FDX","FedEx Express"}, {"IBE","Iberia"}, {"JBU","JetBlue"},
    {"KLM","KLM"}, {"QFA","Qantas"}, {"RYR","Ryanair"},
    {"SAS","SAS"}, {"SIA","Singapore Airlines"}, {"SWA","Southwest Airlines"},
    {"THY","Turkish Airlines"}, {"UAE","Emirates"}, {"UAL","United Airlines"},
    {"UPS","UPS Airlines"}, {"VIR","Virgin Atlantic"}, {"WZZ","Wizz Air"},
};

// exact match; a prefix search would shadow 3-char codes
static const char *find_exact(const lookup_t *table, size_t count, const char *code, size_t max)
{
    if (!code || !code[0]) return NULL;
    char normalized[5] = {0};
    size_t i = 0;
    for (; i < max && code[i]; i++) normalized[i] = (char)toupper((unsigned char)code[i]);
    normalized[i] = '\0';
    for (size_t j = 0; j < count; j++) if (strcmp(table[j].code, normalized) == 0) return table[j].name;
    return NULL;
}

static const char *find_prefix(const lookup_t *table, size_t count, const char *code, size_t n)
{
    if (!code || strlen(code) < n) return NULL;
    char normalized[5] = {0};
    for (size_t i = 0; i < n; i++) normalized[i] = (char)toupper((unsigned char)code[i]);
    for (size_t i = 0; i < count; i++) if (strncmp(table[i].code, normalized, n) == 0) return table[i].name;
    return NULL;
}

const char *flightdb_aircraft_name(const char *icao_type)
{
    return find_exact(aircraft, sizeof(aircraft) / sizeof(aircraft[0]), icao_type, 4);
}

const char *flightdb_airline_name(const char *callsign)
{
    return find_prefix(airlines, sizeof(airlines) / sizeof(airlines[0]), callsign, 3);
}
