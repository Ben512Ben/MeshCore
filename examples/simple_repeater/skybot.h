#pragma once
/*
 * Astronomy for the hike bot: constellations, the Moon's and planets' place among them, eclipses and short notes.
 * Planet positions: JPL "Approximate Positions of the Planets", Table 1 (valid 1800 to 2050).
 * Constellations are the real (IAU) ones along the ecliptic, not horoscope dates.
 */
#include <math.h>

#define SKY_RAD 0.017453292519943295

struct SkyCon { const char* name; float from; const char* tip; };   // from: J2000 ecliptic longitude where it starts
static const SkyCon SKY_CONS[] = {
  {"Pisces", 351.6f, "faint; look for a ring of dim stars below the Square of Pegasus"},
  {"Aries", 29.0f, "a short bent line of three stars"},
  {"Taurus", 53.5f, "orange Aldebaran in a V of stars, and the Pleiades cluster"},
  {"Gemini", 90.4f, "two bright stars side by side, Castor and Pollux"},
  {"Cancer", 118.3f, "very faint, between Gemini and Leo"},
  {"Leo", 138.2f, "bright Regulus below a hook of stars (upside down from here)"},
  {"Virgo", 174.0f, "follow the sky to bright blue-white Spica"},
  {"Libra", 218.0f, "a faint kite shape between Virgo and Scorpius"},
  {"Scorpius", 241.1f, "red Antares and a long curled tail, high in winter"},
  {"Ophiuchus", 248.0f, "a large faint shape above Scorpius; the 13th ecliptic constellation"},
  {"Sagittarius", 266.6f, "a teapot shape toward the centre of the Milky Way"},
  {"Capricornus", 299.7f, "a faint wide triangle"},
  {"Aquarius", 327.6f, "faint stars, with a small Y shape"},
};
#define SKY_CON_COUNT ((int)(sizeof(SKY_CONS) / sizeof(SKY_CONS[0])))

static int skyConAt(double lonJ2000) {
  double l = fmod(lonJ2000, 360.0);
  if (l < 0) l += 360.0;
  int best = 0;   // Pisces also covers 0 to 29
  for (int i = 1; i < SKY_CON_COUNT; i++) if (l >= SKY_CONS[i].from && (i == 1 || l >= SKY_CONS[1].from)) best = i;
  if (l >= SKY_CONS[0].from) best = 0;
  return best;
}

// evening constellations by month (about 8 pm, looking from SE Qld)
static const char* const SKY_MONTH[12] = {
  "Taurus, Gemini and Aries", "Taurus, Gemini and Cancer", "Gemini, Cancer and Leo", "Cancer, Leo and Virgo",
  "Leo, Virgo and Libra", "Virgo, Libra and Scorpius", "Libra, Scorpius and Sagittarius", "Scorpius, Sagittarius and Capricornus",
  "Sagittarius, Capricornus and Aquarius", "Capricornus, Aquarius and Pisces", "Aquarius, Pisces and Aries", "Pisces, Aries and Taurus",
};

// JPL Table 1: a, e, I, L, long.peri, long.node and their rates per century
struct SkyOrbit { const char* name; double v[6]; double r[6]; };
static const SkyOrbit SKY_ORB[] = {
  {"Mercury", {0.38709927, 0.20563593, 7.00497902, 252.25032350, 77.45779628, 48.33076593},
              {0.00000037, 0.00001906, -0.00594749, 149472.67411175, 0.16047689, -0.12534081}},
  {"Venus",   {0.72333566, 0.00677672, 3.39467605, 181.97909950, 131.60246718, 76.67984255},
              {0.00000390, -0.00004107, -0.00078890, 58517.81538729, 0.00268329, -0.27769418}},
  {"Earth",   {1.00000261, 0.01671123, -0.00001531, 100.46457166, 102.93768193, 0.0},
              {0.00000562, -0.00004392, -0.01294668, 35999.37244981, 0.32327364, 0.0}},
  {"Mars",    {1.52371034, 0.09339410, 1.84969142, -4.55343205, -23.94362959, 49.55953891},
              {0.00001847, 0.00007882, -0.00813131, 19140.30268499, 0.44441088, -0.29257343}},
  {"Jupiter", {5.20288700, 0.04838624, 1.30439695, 34.39644051, 14.72847983, 100.47390909},
              {-0.00011607, -0.00013253, -0.00183714, 3034.74612775, 0.21252668, 0.20469106}},
  {"Saturn",  {9.53667594, 0.05386179, 2.48599187, 49.95424423, 92.59887831, 113.66242448},
              {-0.00125060, -0.00050991, 0.00193609, 1222.49362201, -0.41897216, -0.28867794}},
};

static void skyHelio(int p, double T, double* x, double* y, double* z) {
  double e[6];
  for (int i = 0; i < 6; i++) e[i] = SKY_ORB[p].v[i] + SKY_ORB[p].r[i] * T;
  double a = e[0], ec = e[1], I = e[2] * SKY_RAD, w = (e[4] - e[5]) * SKY_RAD, O = e[5] * SKY_RAD;
  double M = fmod(e[3] - e[4], 360.0) * SKY_RAD;
  double E = M + ec * sin(M);
  for (int i = 0; i < 6; i++) E += (M - (E - ec * sin(E))) / (1.0 - ec * cos(E));
  double xo = a * (cos(E) - ec), yo = a * sqrt(1.0 - ec * ec) * sin(E);
  *x = (cos(w) * cos(O) - sin(w) * sin(O) * cos(I)) * xo + (-sin(w) * cos(O) - cos(w) * sin(O) * cos(I)) * yo;
  *y = (cos(w) * sin(O) + sin(w) * cos(O) * cos(I)) * xo + (-sin(w) * sin(O) + cos(w) * cos(O) * cos(I)) * yo;
  *z = (sin(w) * sin(I)) * xo + (cos(w) * sin(I)) * yo;
}

// geocentric J2000 ecliptic longitude and latitude of a planet, and of the Sun
static void skyGeo(int p, long utc, double* lon, double* lat, double* sunLon) {
  double T = ((double)utc / 86400.0 + 2440587.5 - 2451545.0) / 36525.0;
  double px, py, pz, ex, ey, ez;
  skyHelio(p, T, &px, &py, &pz);
  skyHelio(2, T, &ex, &ey, &ez);
  double x = px - ex, y = py - ey, z = pz - ez;
  *lon = atan2(y, x) / SKY_RAD;
  *lat = atan2(z, sqrt(x * x + y * y)) / SKY_RAD;
  *sunLon = atan2(-ey, -ex) / SKY_RAD;
}

// height above the horizon in degrees at a UTC time, seen from (latd, lond)
static double skyAlt(double lon, double lat, long utc, double latd, double lond) {
  double ecl = 23.43928 * SKY_RAD, l = lon * SKY_RAD, b = lat * SKY_RAD;
  double x = cos(b) * cos(l), y = cos(b) * sin(l) * cos(ecl) - sin(b) * sin(ecl), z = cos(b) * sin(l) * sin(ecl) + sin(b) * cos(ecl);
  double ra = atan2(y, x), dec = asin(z);
  double d = (double)utc / 86400.0 + 2440587.5 - 2451545.0;
  double H = fmod(280.46061837 + 360.98564736629 * d + lond, 360.0) * SKY_RAD - ra;
  return asin(sin(latd * SKY_RAD) * sin(dec) + cos(latd * SKY_RAD) * cos(dec) * cos(H)) / SKY_RAD;
}

// eclipses seen from Brisbane (local dates; penumbral ones left out)
struct SkyEclipse { uint16_t y; uint8_t m, d, solar; const char* what; };
static const SkyEclipse SKY_ECL[] = {
  {2028, 7, 7, 0, "partial lunar"},  {2028, 7, 22, 1, "partial solar"},  {2029, 1, 1, 0, "total lunar"},
  {2030, 6, 16, 0, "partial lunar"}, {2030, 11, 25, 1, "partial solar (near sunset)"},
  {2032, 4, 25, 0, "total lunar"},   {2032, 10, 19, 0, "total lunar"},   {2033, 4, 15, 0, "total lunar"},
  {2033, 10, 8, 0, "total lunar"},   {2035, 3, 10, 1, "partial solar"},  {2037, 1, 31, 0, "total lunar"},
  {2037, 7, 13, 1, "total solar"},   {2038, 12, 26, 1, "partial solar"}, {2039, 6, 7, 0, "partial lunar"},
  {2039, 11, 30, 0, "partial lunar"},{2040, 5, 11, 1, "partial solar"},  {2040, 5, 26, 0, "total lunar"},
  {2040, 11, 19, 0, "total lunar"},
};
#define SKY_ECL_COUNT ((int)(sizeof(SKY_ECL) / sizeof(SKY_ECL[0])))

struct SkyNote { const char* keys; const char* text; };
static const SkyNote SKY_NOTES[] = {
  {"southern cross;find south;which way is south;where is south;crux",
   "Southern Cross: extend its long axis about 4.5 times its length, then drop straight to the horizon. That's about south.~"
   "The two bright Pointers help you pick the right cross. Use it as a backup, not instead of a map and compass."},
  {"milky way;galactic centre;galactic center",
   "Milky Way: the bright centre is best seen about March to October, on moonless nights away from town lights.~"
   "Look toward Scorpius and Sagittarius. In winter it passes almost overhead."},
  {"stargazing;star gazing;stargaze;star gazing tips;looking at stars;see the stars",
   "Stargazing: give your eyes about 20 minutes to adjust, use a red torch light, and pick a moonless night.~"
   "Get away from town lights, dress warmly and ask me which planets or constellations are up."},
  {"solstice;solstices;equinox;equinoxes;longest day;shortest day",
   "Summer solstice is about 22 Dec (longest day), winter about 21 Jun (shortest). Equinoxes: about 20 Mar and 23 Sep.~"
   "In winter SE Qld has about 3.5 hours less daylight than in summer, so start walks earlier."},
  {"comet;comets;halley;halleys comet",
   "A comet is an icy body orbiting the Sun; near it, it grows a glowing head and tail. It drifts over nights, not seconds.~"
   "Meteors are quick streaks of dust burning up. Bright comets often come with little warning. Halley's returns in 2061."},
};
#define SKY_NOTE_COUNT ((int)(sizeof(SKY_NOTES) / sizeof(SKY_NOTES[0])))
