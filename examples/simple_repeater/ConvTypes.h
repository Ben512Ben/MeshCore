#pragma once
// ---------------------------------------------------------------------------------------------------------------
// ConvTypes.h - the plain types shared by the conversation engine (ConvBot.h) and MyMesh.h: limits, enums and the request
// structure. No code and no static data here, so it can be included anywhere without copies of the engine's tables.
// ---------------------------------------------------------------------------------------------------------------
#include <stdint.h>

#define CV_REPS        3
#define CV_NAMES_MAX   96
#define CV_NAME_TOKS   4
#define CV_TOK_MAX     48
#define CV_TOK_LEN     28
#define CV_PEOPLE      8
#define CV_CLI_LEN     100
#define CV_SAY_LEN     150
#define CV_CONFIRM_S   300      // a change waiting for "yes" is dropped after this long
#define CV_CAND_MAX    6

enum { CV_NONE = 0, CV_SAY, CV_READ, CV_CLI, CV_SLEEP, CV_WAKE, CV_LATER, CV_MORE };

enum { CT_NONE = 0, CT_BATT, CT_TEMP, CT_TX, CT_NEIGH, CT_SNR, CT_SLEEPST, CT_VER, CT_UP, CT_CLOCK, CT_STATUS, CT_HEARD,
       CT_NOISE, CT_PKTS, CT_BOARD, CT_HOPS, CT_GET, CT_RADIO, CT_NAME, CT_LOC };

#define CVF_ADDED  1   // name flags given by the host: an added (standard firmware) repeater ...
#define CVF_TRAIL  2   // ... and/or a trailbot repeater (in the command channel ledger)

struct CvIntent {
  uint8_t kind;          // CV_*
  uint8_t topic;         // CT_* (CV_READ)
  uint8_t live;          // the person wants fresh data
  uint8_t all;           // "all repeaters"
  uint8_t confirmed;     // a change the person has said "yes" to
  uint8_t retry;         // this is a repeat of the last request
  uint8_t compare;       // two repeaters compared
  uint8_t nrep;
  uint8_t later_kind;    // CV_LATER: the kind of request to run again
  uint8_t noreply;       // CV_LATER: the change was sent and got no reply (it is reminded, not sent again)
  int16_t rep[CV_REPS];  // indexes into the names given to cvHear
  uint8_t idlen;         // CT_SNR: a neighbour id of 1 to 3 bytes
  uint8_t id[3];
  uint32_t minutes;      // CV_SLEEP: sleep this long (0 = until woken); CV_LATER: ask again in this long
  char cli[CV_CLI_LEN + 1];   // CV_CLI: the command (also CT_GET: "get dutycycle")
  char say[CV_SAY_LEN + 1];   // CV_SAY: what to say
};

