#pragma once
/*
 * ELIZA-style chat rules for the bot channel (item 33). Trigger: a message that starts with '!' and is not a trail, town, region or signal request, e.g. "!hello".
 * Compiled into the firmware (flash). To change what the bot says, edit this file and rebuild.
 *
 * A rule is: { keys, priority, flags, replies }
 *   keys      one or more keyword phrases separated by ';'. They match whole words anywhere in the message.
 *             The message is lowercased, punctuation and apostrophes are removed, and contractions are expanded
 *             first ("I'm" becomes "i am", "can't" becomes "cannot", "mum" becomes "mother"), so keys are written
 *             in that form: lowercase letters, digits and single spaces only. tools/chatbot_test checks this.
 *   priority  the matching rule with the highest priority wins (ties: the earlier rule). 100 = emergency,
 *             90 safety tips, 60 feelings, 50 hiking topics, 42 "I am / I feel / I want ...", 40 and below = weaker
 *             topics, 20 and below = very generic words ("what", "why", "i").
 *   flags     CHAT_REMEMBER: keep what the person said and bring it up again later.
 *   replies   templates separated by '|', used in turn so the bot does not repeat itself. Every rule needs at
 *             least one template with no % & or $ in it. In a template:
 *               %  what the person said after the keyword, with I and you swapped ("my feet hurt" gives "feet hurt")
 *               &  the keyword and what follows, swapped ("my feet hurt" gives "your feet hurt")
 *               $  the remembered line from this person earlier
 *               @  the person's name (the text before the ": " in their message)
 *             A template that needs % & or $ is skipped when there is nothing to put in.
 *               ^  just before a % : the template is skipped when what the person said starts with be, been, am, is,
 *                  are, was, have, will, going, not ... ("What if you don't ^%?" is fine for "go home" but not for
 *                  "be hiking today"). The ^ itself is never printed.
 *   Keep a template to about 90 characters or fewer. A reply is cut to fit the 134 character message limit
 *   (which includes the repeater's name), at a word boundary.
 */

#include <stdint.h>

#define CHAT_REMEMBER 1
#define CHAT_NOJOKE   2   // no random joke after this rule's reply (toilet, goodbye ...)
#define CHAT_JOKE     4   // the joke rule itself: "tell me a joke" always gets one, about the topic if the message has one

struct ChatRule {
  const char* keys;
  uint8_t prio;
  uint8_t flags;
  const char* replies;
};

static const ChatRule CHAT_RULES[] = {
  // ============ emergencies and safety (these always win) ============
  {"kill myself;end my life;want to die;suicide;suicidal;self harm;hurt myself;do not want to live;no reason to live;better off dead", 100, 0,
   "You matter, @. Call Lifeline 13 11 14, or 000 if you are in danger.|@, tell someone near you and call Lifeline 13 11 14. You are not alone."},
  {"snake bite;snakebite;bitten by a snake;bitten by snake", 100, 0,
   "Snake bite: keep still, bandage firmly up the limb, and call 000. Do not wash it.|Snake bite is an emergency. Stay still, firm bandage, call 000."},
  {"heart attack;chest pain;cannot breathe;unconscious;not breathing;bleeding;broken leg;broken ankle;broken arm;broken bone;heat stroke;passed out;seizure;badly hurt;badly injured;severely injured;i am injured", 100, 0,
   "Sounds serious. Call 000 (112 on mobile) now. I'm only a bot; mesh may not reach help.|With no signal, use a PLB or EPIRB if you carry one, and stay put."},
  {"need help;help me;please help;urgent;emergency;sos;mayday;call for help;need rescue;need rescuing", 100, 0,
   "Is this an emergency? Call 000 (112 on mobile). I'm only a bot.|If you need urgent help, call 000. Mesh messages may not reach rescuers."},
  {"lost;cannot find the track;cannot find the trail;cannot find the path;i am off track;i am off the track;we are off track;we are off the track;wrong way;turned around", 95, 0,
   "Lost? Stop, stay put, stay warm. Call 000 if you can. Mesh may not reach help.|Stay where you are. Go back only to the last sign you know. Call 000 if unsafe."},
  {"snake;snakes", 90, 0,
   "Give snakes space, stay calm, and back away slowly. If bitten, stay still and call 000.|Most snakes just want to leave. Walk around, don't poke. If bitten, call 000."},
  {"lightning;thunder;thunderstorm;storm", 90, 0,
   "Storm: get off ridges and open ground, away from tall trees. Crouch low, spread out.|Check bom.gov.au before you walk. Storms build fast on the escarpment."},
  {"no water;out of water;ran out of water;dehydrated;dehydration", 90, 0,
   "Rest in shade, sip slowly, and turn back early. Call 000 if you feel confused or faint."},
  {"creek crossing;flooded;flood;river crossing;creek is up", 90, 0,
   "Don't cross a flooded creek. Water rises fast. Wait, or turn back."},
  {"leech;leeches", 90, 0,
   "Flick leeches off sideways with a fingernail. They drop off on their own, too."},
  {"tick;ticks", 90, 0,
   "Kill the tick with an ether-based spray (freeze it, don't squeeze it). If it won't drop off, see a doctor."},
  {"spider;spiders", 90, 0,
   "Most spiders are harmless. For a funnel-web bite, bandage firmly and call 000."},
  {"dark;night;sunset;nightfall;torch", 70, 0,
   "After dark? Slow down, stay on the track, use a torch. If unsure, stop and wait for light."},
  {"track closed;trail closed;closure;closures;alerts;park alert", 70, 0,
   "Check parks.qld.gov.au for closures before you walk. I only know the usual facts."},
  {"weather;forecast", 65, 0,
   "I can't see the weather. Check bom.gov.au or the BOM app before you walk."},

  // ============ moods and small talk ============
  {"excited;stoked;pumped;can not wait;cannot wait", 61, 0,
   "Love that energy! What's got you fired up?|Ha, you sound stoked. What's the plan?|That's awesome. I'm keen to hear about it.|Nice! Big day coming up?"},
  {"knackered;exhausted;so tired;buggered;worn out;wrecked", 61, 0,
   "Ouch, sounds like you earned a sit down.|Oof. Feet up, you've done enough.|That's a proper tired. Big one, was it?|Fair enough. Get some food and a rest in."},
  {"frustrated;annoyed;fed up;cranky;over it", 61, 0,
   "Ugh, that's frustrating. What happened?|Yeah, that'd get to me too.|Fair enough to be over it. Want to vent?|That's a pain. I'm listening."},
  {"same here;me too;same", 21, 0,
   "Ha, good to know it's not just you.|Yeah? Great minds.|Fair enough!"},
  {"not really;not much", 21, 0,
   "Fair enough. We can talk about something else.|No worries.|All good, no pressure."},
  {"yeah nah;nah all good;all good", 21, 0,
   "No dramas.|Sweet as.|Good stuff."},
  {"awesome;amazing;beautiful;was great;so good", 41, 0,
   "That sounds brilliant.|Love it. What was the best bit?|Nice, those are the good days."},
  {"bored;nothing to do", 45, 0,
   "Sounds like you need a walk. Ask me for one!|Boredom's a fine excuse to get outside.|Want a walk idea?"},
  // ============ feelings ============
  {"depressed;hopeless;miserable;unhappy;lonely;anxious;overwhelmed;anxiety;depression", 60, 0,
   "I'm sorry you feel that way, @. Talking to a real person helps. Lifeline is 13 11 14.|That sounds heavy, @. Is there someone you can talk to? Lifeline is 13 11 14.|I'm only a bot, but I'm listening. What's making you feel that way?"},
  {"sad;upset;crying;stressed;worried;scared;afraid;nervous", 55, 0,
   "I'm sorry to hear that. What do you think is behind it?|Tell me more about how you feel.|How long have you felt like that?|What would help right now, @?"},
  {"angry;mad;furious;annoyed;frustrated;irritated", 55, 0,
   "I'm sorry you feel that way. What's causing it?|Take a breath, @. What's frustrating you?|Does the anger help here?"},
  {"happy;great;awesome;amazing;fantastic;wonderful;excellent;fun", 45, 0,
   "Glad to hear it, @. What's making it good?|That's great. Tell me more.|What's the best part?"},
  {"bad;terrible;awful;horrible;rough", 45, 0,
   "I'm sorry. What happened?|That sounds rough. Tell me more.|What's the worst part?"},

  // ============ hiking and the outdoors ============
  {"tired;exhausted;knackered;sore;blister;blisters", 50, 0,
   "Tired is allowed. Rest, snack, sip some water. What's the next stretch like?|How long have you been walking, @?|Rest in the shade for a bit. Does your body say stop or just slow down?"},
  {"hungry;snack;snacks;food;lunch;breakfast", 50, 0,
   "Food always helps on a hike. What did you pack?|Hunger is just the mountain asking for a snack stop.|Do you have enough to eat for the way back?"},
  {"thirsty;water", 50, 0,
   "Sip often, not all at once. How much water do you have left?|Water is the one thing not to skimp on. How much have you got?"},
  {"hot;heat;sweating;sweaty", 50, 0,
   "Heat is no joke. Shade, water, slow pace. How are you feeling?|Hot already? Maybe an earlier start or a creek stop next time."},
  {"cold;freezing;chilly", 50, 0,
   "Layers are your friend. Do you have a jacket with you?|Cold? Keep moving gently and add a layer."},
  {"rain;raining;wet;drizzle", 50, 0,
   "Rain makes rocks slippery. Take it slow, @.|Wet walking has a charm, until the boots fill up. How's the track?|Check the creek crossings if it has been raining."},
  {"mud;muddy;slippery;slippy", 50, 0,
   "Slow steps, short strides, poles help. Slippery rock is the usual culprit."},
  {"steep;climb;climbing;uphill;stairs;steps", 50, 0,
   "Steep ones are best taken slow and steady. How far to the top?|Short steps, steady breath. You'll feel it later in a good way.|Pace yourself. Breathe in rhythm with your steps."},
  {"view;views;lookout;summit;top;peak", 50, 0,
   "Views make it worth it. What can you see?|Summit time! How does it feel up there?|Take a photo, then take a breath. Enjoy it, @."},
  {"waterfall;falls;rock pool;swim;swimming", 50, 0,
   "Falls are best after rain, but only swim where the creek is low and you know it is safe.|Check how deep a pool is before jumping in. What does it look like?"},
  {"koala;wallaby;lyrebird;platypus;wildlife;bird;birds;kangaroo;echidna;goanna;frog", 50, 0,
   "Lucky you! Keep your distance and let it do its thing.|Tell me more about what you saw, @.|Wildlife is the best bonus of any walk."},
  {"dog;dogs", 50, 0,
   "Most national parks don't allow dogs. Check the rules before you go."},
  {"kids;children;baby;toddler", 50, 0,
   "Short, easy tracks are best with kids. Try !trails and look for Gr 1 or 2.|How old are the kids, @?"},
  {"car;parking;carpark;drive;driving", 50, 0,
   "Carparks can be busy on weekends. Arrive early for the best spots.|How was the drive up?"},
  // ---- toilets: 58 = "are there toilets?", 57 = number one, 56 = number two or just "I need the toilet" ----
  // (poo, pee, wee, shit, crap and piss only count in a need-phrase, so "koala poo on the track" or "a wee hill" are left alone)
  {"are there toilets;are there any toilets;is there a toilet;is there toilets;is there a loo;are there loos;is there a dunny;"
   "are there dunnies;any toilets;any loos;any dunnies;any bathrooms;any restrooms;toilets at;toilet at;toilets on;toilets there;"
   "toilets near;toilet facilities;toilets available;have toilets;has toilets;have a toilet;has a toilet;where is the toilet;"
   "where are the toilets;where is the loo;where are the loos;where is the dunny;where can i find a toilet;is there a bathroom;"
   "are there bathrooms;is there a restroom;do they have toilets;do they have a toilet", 58, CHAT_NOJOKE,
   "Not all trailheads have toilets. Take toilet paper and a small shovel if necessary."},
  {"need a pee;need to pee;have to pee;going to pee;want to pee;got to pee;need a quick pee;need a wee;need to wee;have to wee;"
   "going to wee;want to wee;got to wee;need a quick wee;need a piss;need to piss;have to piss;going to piss;want to piss;"
   "got to piss;need a quick piss;need to do number one;need to do a number one;do number one;do a number one;need a number one;"
   "do number 1;do a number 1;busting for a pee;bursting for a pee;busting for a wee;bursting for a wee;busting for a piss;"
   "bursting for a piss;busting to pee;bursting to pee;busting to wee;bursting to wee;taking a piss;take a piss;taking a pee;"
   "take a pee;taking a wee;take a wee", 57, CHAT_NOJOKE,
   "Go a safe distance off track, out of view."},
  {"toilet;toilets;loo;loos;dunny;dunnies;bathroom;bathrooms;restroom;shitter;need a shit;need to shit;have to shit;going to shit;"
   "want to shit;got to shit;need a poo;need to poo;have to poo;going to poo;want to poo;got to poo;need a crap;need to crap;"
   "have to crap;going to crap;want to crap;got to crap;taking a crap;take a crap;need to do number two;need to do a number two;"
   "do number two;do a number two;need a number two;do number 2;do a number 2;need a number 2;busting for a shit;bursting for a shit;"
   "busting for a poo;bursting for a poo;busting for a crap;bursting for a crap", 56, CHAT_NOJOKE,
   "Go a safe distance off track, out of view, away from water. Dig a 15cm hole, bury it when finished."},
  {"coffee;cafe;beer;pub;pie", 50, 0,
   "A coffee or a cold one after a walk is part of the deal.|The best part of a long walk is the pie and coffee after."},
  {"map;gps;navigation;compass", 50, 0,
   "Carry a map and keep your phone charged. Don't rely on one thing.|Download offline maps before you go."},
  {"hike;hiking;bushwalk;bushwalking;walking;walk;trek;trekking", 40, 0,
   "Where are you walking? Try !trails to see what's nearby.|How long have you been walking today?|Tell me about your walk, @."},
  {"trail;trails;track;tracks", 40, 0,
   "Try !trails for trail info, or tell me where you're headed.|Ask me about a trail by name, or try !trails to browse by region."},
  {"mesh;meshcore;repeater;node;radio;lora;antenna;signal;range", 40, 0,
   "Mesh is magic. What are you running, @?|I live inside a repeater, so I'm biased. How's your signal?|Range depends on height and line of sight. Higher is better."},
  {"test", 40, 0,
   "Try !test for a signal report, @. Or just chat: !hello"},
  {"joke;funny;laugh;jokes", 66, CHAT_JOKE,
   "Why did the hiker bring a ladder? It was a steep trail.|I'd tell a joke about the trail, but it's all uphill.|What do you call a hiker who never gets lost? A liar.|How do trees get on the internet? They log in.|What do you call a snake that works for the Parks service? A civil serpent.|Why did the scarecrow win an award? He was outstanding in his field.|I hiked 10 km today. My phone says 4. We are not speaking.|Hiking tip: the way back is always longer. Scientists call this physics.|Why don't hikers play hide and seek? Good luck hiding when everyone follows the trail.|What did the mountain say to the hiker? Nothing, it just rocks.|Why did the boot go to the party? It wanted to get laced.|What is a hiker's favourite snack? Trail mix, obviously."},
  {"fact;trivia;did you know;facts", 45, 0,
   "Fact: Lamington and Springbrook are part of the Gondwana Rainforests World Heritage Area.|Fact: Captain Cook named the Glass House Mountains in 1770, after glass furnaces.|Fact: Natural Bridge has a glow worm colony. Best after dark. Try !natural bridge.|Fact: Mount Coot-tha is a short walk from the Brisbane CBD. Try !mount coot-tha."},
  {"bored", 45, 0,
   "Bored? Try !joke, or !fact. Or !trails to plan the next one.|Tell me where you walked last, @."},
  {"weekend;today;tomorrow;yesterday;tonight", 30, 0,
   "What are you planning, @?|Tell me more about your plans."},

  // ============ about the bot ============
  {"who are you;what are you;your name;are you a bot;are you real;are you human;are you ai;are you alive", 45, 0,
   "I'm a little chat bot in a radio. No cloud, no brain, just rules.|I'm a bot, @. A very small one. What would you like to talk about?|No internet here. Just rules running on a LoRa board."},
  {"who made you;who built you;who wrote you;who created you;who programmed you", 45, 0,
   "Someone with a radio and plenty of curiosity wrote my rules.|A hiker who got a bit carried away with a radio."},
  {"how are you;how are you going;how is it going;how you doing;how are things", 45, 0,
   "Running fine, thanks. How are you, @?|I'm a radio. I'm doing well. How are you?"},
  {"are you smart;are you intelligent;do you understand;do you think", 45, 0,
   "Not really. I match patterns. But I try to listen.|I understand about as much as a rock. A very friendly rock."},
  {"computer;computers;ai;chatgpt;robot;machine;artificial", 35, 0,
   "Do computers worry you?|I'm not an AI, just rules running on a radio.|What do you think machines have to do with this?"},
  {"help", 25, 0,
   "I'm a hiking helper. Ask me about trails, gear or timing. Emergencies: call 000.|Try !hello, !joke or !fact. Trails: !trails. Emergency: 000."},

  // ============ greetings, thanks, goodbyes ============
  {"hello;hi;hey;howdy;good morning;good afternoon;good evening;morning;afternoon;evening;yo;hiya;heya;hullo;greetings", 38, 0,
   "Hello @. What's on your mind?|Hi @. How are you finding the trails?|G'day @. How can I help?|Hey @. Tell me what you're up to.|Hello there, @. What are you up to today?|Hi @, good to hear from you. How can I help?"},
  {"bye;goodbye;see you;cya;goodnight;catch you later", 38, CHAT_NOJOKE,
   "Bye @. Stay safe out there.|See you, @. Enjoy the walk.|Goodbye @. Let the mountain take care of you.|Catch you later, @. Take water.|Bye for now, @. Tell me how it goes."},
  {"thanks;thank you;cheers;ta;appreciate it", 38, 0,
   "You're welcome, @.|Any time.|Happy to chat.|No worries.|Glad to help, @.|My pleasure."},

  // ============ what the person says about themselves (ELIZA core) ============
  {"i am", 42, CHAT_REMEMBER,
   "How long have you been ^%?|Why are you %?|How does it feel to be ^%?|Did you come to me because you are %?|Do you believe it is normal to be ^%?|Tell me more."},
  {"i feel", 42, CHAT_REMEMBER,
   "Tell me more about feeling %.|Do you often feel %?|What makes you feel %?|When you feel %, what do you do?|Is feeling % new for you?|Tell me more about how you feel."},
  {"i want", 42, CHAT_REMEMBER,
   "Why do you want %?|What would it mean to you if you got %?|What if you never got %?|Do you really want %?|What would you do if you got %?|What do you want, really?"},
  {"i need", 42, CHAT_REMEMBER,
   "Why do you need %?|Would it really help you to get ^%?|Are you sure you need %?|What if you did not get ^%?|What do you need most?"},
  {"i think", 42, 0,
   "Do you really think %?|But you are not sure %?|What makes you think %?|Does it worry you that %?|Why do you think that?"},
  {"i believe", 42, 0,
   "Why do you believe %?|What if it was not true that %?|Do you always believe that?"},
  {"i have", 42, CHAT_REMEMBER,
   "Why do you tell me you have %?|Have you really got ^%?|Tell me more about having %.|How long have you had that?"},
  {"i was", 42, CHAT_REMEMBER,
   "Were you really %?|Why do you tell me you were %?|What does it mean that you were %?|What happened?"},
  {"i will", 42, 0,
   "Do you really expect to %?|What if you don't ^%?|Is that a plan or a hope?"},
  {"i like", 42, 0,
   "What do you like most about %?|Why do you like %?|What else do you like?"},
  {"i love", 42, 0,
   "Tell me more about loving %.|What is it about that you love?|That sounds important to you."},
  {"i hate", 42, 0,
   "What makes you hate %?|Does hating that help?|What would change if it were different?"},
  {"i know", 42, 0,
   "How do you know %?|Are you certain %?|Who told you that?"},
  {"i hope", 42, 0,
   "What would happen if %?|Do you often hope for things like that?|What do you do while you wait?"},
  {"i miss", 42, 0,
   "What do you miss most about %?|How long has it been?|Does missing it make you want to do something?"},
  {"i wish", 42, 0,
   "Why do you wish %?|What would change if %?|Is that likely?"},
  {"i cannot", 42, 0,
   "What makes you think you cannot %?|Have you tried to %?|What would happen if you tried to %?|Perhaps you could, if you really wanted to."},
  {"i do not", 42, 0,
   "Why don't you ^%?|Do you wish you could %?|What if you could %?|Why not? Tell me more."},
  {"i did not", 42, 0,
   "Why didn't you ^%?|What stopped you?|Would you do it differently next time?"},
  {"i never", 42, 0,
   "Never? Really? What stops you?|Is it that you can't, or that you won't?|Would you like to change that?"},
  {"i always", 42, 0,
   "Always? Can you think of an exception?|Why do you think it is always so?|What would break the pattern?"},
  {"my", 35, CHAT_REMEMBER,
   "Why do you say &?|Is it important to you that &?|Does it bother you that &?|Tell me more about that.|Let's talk more about that."},
  {"mother;father;family;parents;wife;husband;partner;brother;sister;friend;friends;son;daughter", 35, 0,
   "Tell me more about your family.|Who else in your family comes to mind?|How do you get along with them?|What does that remind you of?"},
  {"dream;dreams;nightmare", 35, 0,
   "What does that dream suggest to you?|Do you dream often?|What persons appear in your dreams?"},
  {"remember", 35, 0,
   "What else do you remember?|Why do you recall that now?|What does it remind you of?"},
  {"can you", 35, 0,
   "Do you want me to be able to %?|Perhaps you would like me to be able to %.|If I could %, what would you do?|What would you like me to do?"},
  {"do you", 35, 0,
   "Do I %? Why do you ask?|Would it matter to you if I did?|What do you think, @?"},
  {"you are", 35, 0,
   "What makes you think I am %?|Does it please you to believe I am %?|Perhaps you would like to be %.|We were talking about you, not me."},
  {"you cannot;you will not;you do not;you did not", 35, 0,
   "Why do you think &?|Does it matter to you that &?|Perhaps you wish &?|We were talking about you, not me."},
  {"sorry;apologise;apologies", 30, 0,
   "No need to apologise, @.|Apologies aren't needed here.|What feelings come up when you say sorry?"},
  {"perhaps;maybe;possibly;not sure", 30, 0,
   "You don't seem certain.|Why the uncertain tone?|Can't you be more positive?"},
  {"because", 30, 0,
   "Is that the real reason?|Does that explain anything else?|What other reasons come to mind?"},
  {"yes;yeah;yep;sure;definitely;absolutely;ok;okay", 20, 0,
   "You seem quite sure.|I see. Tell me more.|OK. Go on.|Can you say more?"},
  {"no;nope;nah", 20, 0,
   "Why not?|Are you saying no just to be difficult?|You are being a bit negative.|Why do you say no?"},
  {"why", 15, 0,
   "Why do you ask?|What do you think?|Does that question interest you?|Why do you think that matters?"},
  {"what", 15, 0,
   "What do you think?|Why do you ask that?|What answer would please you most?|What comes to mind when you ask that?"},
  {"how", 15, 0,
   "How do you suppose?|Is that what you really want to know?|What do you think, @?"},
  {"where", 15, 0,
   "Where do you think?|Why do you ask where?|Does the place matter to you?"},
  {"when", 15, 0,
   "When do you think?|Why do you ask when?|Is timing important here?"},
  {"who", 15, 0,
   "Who do you think?|Does it matter who?|Why do you want to know?"},
  {"you", 12, 0,
   "We were talking about you, not me.|Why do you bring me into this?|What about you, @?"},
  {"i", 10, 0,
   "You say you %. Tell me more.|Go on, @.|How does that make you feel?"},
};

// no keyword matched: general ELIZA nudges, used in turn
static const char* const CHAT_FALLBACK =
  "Please go on.|Tell me more.|I see. What does that suggest to you?|Interesting. Say more.|How does that make you feel?|"
  "Can you say that another way?|Why do you say that?|Go on, @.|Hmm. What else is on your mind?|"
  "That's a bit beyond a little radio like me. Try !trails.|Is that so?|And how long has that been on your mind?";

// the message was just "*"
static const char* const CHAT_EMPTY =
  "Yes, @? What's on your mind?|Say something after the !, like !hello.|I'm listening, @.";

// the same person sent the same message twice within a few minutes (CHAT_REPEAT_SECS in ChatBot.h; greetings never count)
static const char* const CHAT_REPEAT =
  "Same again, @? Say it another way and I'll try.|I heard that one, @. Anything else on your mind?|You said that a moment ago, @. Want to put it differently?";

// no keyword matched and this person said something earlier worth coming back to ($)
static const char* const CHAT_MEMORY =
  "Earlier you said $. Tell me more.|Does it still matter that $?|Going back: $. Why do you think that is?|Can we go back to when you said $?";

#define CHAT_RULE_COUNT ((int)(sizeof(CHAT_RULES) / sizeof(CHAT_RULES[0])))

// ---------------------------------------------------------------------------------------------------------------
// Jokes about what is being talked about. Each topic has keywords (matched as whole words, like a rule's keys) and jokes
// ('|' separated, used in turn). A joke is one message: 100 characters or fewer, no % & $ @ ^ characters.
// "tell me a joke about hills" gets one of these; ordinary chat gets one now and then (1 in 10, see chatbotReply).
// A trail the person asked about last (Gr 4 or 5 = JT_STEEP, Gr 1 or 2 = JT_EASY) gives a topic when they mention a walk.
#define JT_STEEP 0
#define JT_EASY  1

struct ChatJokeTopic {
  const char* keys;
  const char* jokes;
};

static const ChatJokeTopic CHAT_JOKE_TOPICS[] = {
  /* 0 steep or hard */
  {"steep;hill;hills;climb;climbing;uphill;stairs;steps;hard;tough;difficult;summit;peak;mountain",
   "This hill and I have an understanding: it goes up, and I complain about it.|Uphill sections are the trail's way of asking how much you want the view."},
  /* 1 easy */
  {"easy;stroll;gentle;flat;relaxed;beginner;pram;stroller",
   "An easy track is just a hard one that has not met you yet.|Flat tracks are great. Nobody ever got a good story out of one though."},
  /* 2 creeks and water */
  {"creek;creeks;river;waterfall;waterfalls;falls;swim;swimming;rock pool;crossing",
   "Creek crossings: the only time you can say you got your feet wet and meant it.|Waterfalls are just rivers that decided to take the shortcut."},
  /* 3 rain and mud */
  {"rain;raining;drizzle;mud;muddy;wet weather;umbrella;poncho",
   "Rain on the track is just free mud, delivered straight to your boots.|There is no bad weather, only boots that are not waterproof enough."},
  /* 4 tired and sore */
  {"tired;sore;feet;blister;blisters;knees;legs;aching;sleepy",
   "My legs said they would quit two hills ago. I told them they cannot unionise.|Sore feet are just the trail's way of leaving a review."},
  /* 5 food */
  {"food;snack;snacks;lunch;coffee;hungry;sandwich;picnic;breakfast;chocolate",
   "Snacks eaten on the trail have no calories. Those are the rules.|The best part of any hike is sitting down to eat the lunch you carried."},
  /* 6 early starts */
  {"early;sunrise;dawn;alarm;wake up",
   "Sunrise walks: where you get up at 4am to prove you love nature more than sleep.|Early starts: the only time an alarm clock feels like a good idea."},
  /* 7 wildlife */
  {"koala;koalas;kangaroo;kangaroos;wallaby;wallabies;bird;birds;possum;echidna;lyrebird;wildlife;animal;animals;kookaburra;goanna",
   "Kookaburras are not laughing at your jokes. They are laughing at your pace.|The local wildlife is not shy. It is just judging your hiking pace."},
  /* 8 mesh and radio */
  {"mesh;meshcore;radio;lora;repeater;repeaters;signal;antenna;node;battery",
   "Why did the repeater go to therapy? Too many unresolved neighbours.|My signal is like a good hiking buddy: strong up close, quiet when you need it most."},
};
#define CHAT_JOKE_TOPIC_COUNT ((int)(sizeof(CHAT_JOKE_TOPICS) / sizeof(CHAT_JOKE_TOPICS[0])))
