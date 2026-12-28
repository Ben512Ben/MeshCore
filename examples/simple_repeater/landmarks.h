#pragma once
/*
 * Natural landmarks for the hike bot (kept apart from trails.h). Compiled into flash.
 *   keys   normalised names, separated by ';' (lowercase, no punctuation)
 *   text   up to 2 messages separated by '~', each 130 characters or fewer
 *   walk   the exact name of a matching trail in trails.h, or NULL (then no trail is mentioned)
 */
struct Landmark {
  const char* name;
  const char* keys;
  const char* text;
  const char* walk;
};

static const Landmark LANDMARKS[] = {
  {"Mt Warning", "mt warning;mount warning",
   "Mt Warning: a volcanic plug about 1,156 m high in northern NSW. It marks the centre of the old Tweed Volcano.~"
   "Lt James Cook named it in 1770. The volcano last erupted about 23 million years ago.", NULL},
  {"Egg Rock", "egg rock",
   "Egg Rock: a pinnacle about 410 m high in the Numinbah Valley.~"
   "It's a rhyolite plug from a side vent of the Tweed Volcano, left standing as the land around it eroded.", NULL},
  {"Springbrook Pinnacle", "springbrook pinnacle",
   "Springbrook Pinnacle: a peak in the Springbrook region, within the old Tweed Volcano landscape.", "Springbrook Pinnacle"},
  {"Pages Pinnacle", "pages pinnacle",
   "Pages Pinnacle: a volcanic plug about 400 m high, on a ridge between Springbrook and the Numinbah Valley.", "Pages Pinnacle"},
  {"Mount Lindesay", "mount lindesay;mt lindesay;lindesay",
   "Mount Lindesay: a peak about 1,175 m high on the Qld and NSW border.~"
   "Its tiered summit is what's left of lava flows from the old Focal Peak volcano.", NULL},
  {"Mount Barney", "mount barney;mt barney",
   "Mount Barney: twin granophyre peaks in the Scenic Rim. At 1,359 m, it's the second highest peak in South East Queensland.", "Mount Barney South Ridge"},
  {"Mount Maroon", "mount maroon;mt maroon",
   "Mount Maroon: a rugged volcanic peak near Mount Barney in the Scenic Rim, with steep rock faces.", "Mount Maroon Summit Track"},
  {"Currumbin Rock", "currumbin rock;elephant rock",
   "Currumbin Rock, also called Elephant Rock: a volcanic rock formation on Currumbin Beach, Gold Coast.", NULL},
  {"Mount Beerwah", "mount beerwah;mt beerwah;beerwah mountain",
   "Mount Beerwah: at 556 m, the tallest of the Glass House Mountains, a volcanic plug with sheer rock faces.", NULL},
  {"Mount Tibrogargan", "mount tibrogargan;mt tibrogargan;tibrogargan",
   "Mount Tibrogargan: a Glass House Mountains peak of volcanic rock, often likened to a seated gorilla.", "Tibrogargan Circuit"},
  {"Mount Coonowrin", "mount coonowrin;mt coonowrin;coonowrin;crookneck",
   "Mount Coonowrin, or Crookneck: a narrow, bent volcanic spire in the Glass House Mountains.", NULL},
  {"Mount Coolum", "mount coolum;mt coolum",
   "Mount Coolum: a rhyolite dome about 26 million years old on the Sunshine Coast, with six-sided rock columns.", "Mount Coolum Summit Walk"},
  {"Mount Cooroora", "mount cooroora;mt cooroora;cooroora",
   "Mount Cooroora: a 439 m volcanic plug standing over the town of Pomona in the Noosa hinterland.", "Mount Cooroora Climb"},
  {"Table Top Mountain", "table top mountain;table top;tabletop mountain;tabletop",
   "Table Top Mountain: a flat-topped remnant of an old volcano near Toowoomba, overlooking the Lockyer Valley.", "Table Top Mountain Walk"},
  {"Flinders Peak", "flinders peak",
   "Flinders Peak: a volcanic peak about 679 m high, south of Ipswich, the highest of the Flinders Peak group.", "Flinders Peak Summit"},
  {"Nimbin Rocks", "nimbin rocks;nimbin rock",
   "Nimbin Rocks: the remains of eroded volcanic dykes just south of Nimbin.~"
   "They are culturally significant to the Bundjalung people.", NULL},
  {"Mount Chincogan", "mount chincogan;mt chincogan;chincogan",
   "Mount Chincogan: a cone-shaped peak about 309 m high, rising above Mullumbimby.", NULL},
  {"Burleigh Heads", "burleigh heads;burleigh head;burleigh headland",
   "Burleigh Heads: a headland of basalt lava from the Tweed Volcano, with rock columns along the shore.", "Oceanview Track"},
  {"Fingal Head", "fingal head;fingal heads;giants causeway",
   "Fingal Head: a NSW headland known for its basalt columns, often called the Giant's Causeway.", NULL},
  {"Purling Brook Falls", "purling brook falls;purling brook",
   "Purling Brook Falls: a tall waterfall on the Springbrook plateau that drops into a rainforest gorge.", "Purling Brook Falls Circuit"},
  {"Curtis Falls", "curtis falls",
   "Curtis Falls: a rainforest waterfall on Tamborine Mountain, falling into a rock pool below basalt columns.", "Curtis Falls Track"},
  {"Moran's Falls", "morans falls",
   "Moran's Falls: a waterfall of about 80 m in Lamington National Park near O'Reilly's.", "Moran's Falls Track"},
  {"Minyon Falls", "minyon falls;minyon",
   "Minyon Falls: a waterfall of about 100 m over rhyolite cliffs in Nightcap National Park, NSW.", "Minyon Falls Walk"},
  {"Protesters Falls", "protesters falls;protestors falls",
   "Protesters Falls: a rainforest waterfall in Nightcap National Park, named for the 1979 Terania Creek protest.~"
   "The creek is habitat for the endangered Fleay's barred frog.", "Protesters Falls Walk"},
  {"Queen Mary Falls", "queen mary falls",
   "Queen Mary Falls: a waterfall of about 40 m near Killarney, where Spring Creek drops into a gorge.", "Queen Mary Falls Circuit"},
  {"Best of All Lookout", "best of all lookout;best of all",
   "Best of All Lookout: a Springbrook lookout over the Tweed Valley, reached past old Antarctic beeches.", "Best of All Lookout"},
  {"Pinnacle Lookout", "pinnacle lookout",
   "Pinnacle Lookout: a Border Ranges lookout over the Tweed Valley caldera to Mt Warning.", "Pinnacle Walk"},
  {"Twin Falls", "twin falls",
   "Twin Falls: a pair of waterfalls at Springbrook, where you can pass behind the falling water.", "Twin Falls Circuit"},
};
#define LANDMARK_COUNT ((int)(sizeof(LANDMARKS) / sizeof(LANDMARKS[0])))
