#pragma once
/*
 * ELIZA-style chat rules for the bot channel (item 33). Trigger: a message that starts with '!' and is not a trail, town, region or signal request, e.g. "!hello".
 * Compiled into the firmware (flash). To change what the bot says, edit this file and rebuild.
 *
 * A rule is: { keys, priority, flags, replies }
 *   keys      one or more keyword phrases separated by ';'. They match whole words anywhere in the message.
 *             The message is lowercased, punctuation and apostrophes are removed, and contractions are expanded
 *             first ("I'm" becomes "i am", "can't" becomes "cannot", "mum" becomes "mother"), so keys are written
 *             in that form: lowercase letters, digits and single spaces only.
 *   priority  the matching rule with the highest score wins. Score = priority x 100, plus a little for how many WORDS the matched
 *             phrase has (a whole phrase beats one word) and how many of the rule's keys matched (ties: the earlier rule).
 *             A single word key also matches its plural or singular ("knee" matches "knees"). 100 = emergency,
 *             90 safety tips, 60 feelings, 50 hiking topics, 42 "I am / I feel / I want ...", 40 and below = weaker
 *             topics, 20 and below = very generic words ("what", "why", "i").
 *   flags     CHAT_REMEMBER: keep what the person said and bring it up again later.
 *   replies   templates separated by '|', used in turn so the bot does not repeat itself. Every rule needs at
 *             least one template with no % & or $ in it. In a template:
 *               %  what the person said after the keyword, with I and you swapped ("my feet hurt" gives "feet hurt")
 *               &  the keyword and what follows, swapped ("my feet hurt" gives "your feet hurt")
 *               $  the remembered line from this person earlier
 *               @  the person's name (the text before the ": " in their message)
 *               #h #l #d #p #t  something the bot remembers about this person: #h a health problem ("sore knee"), #l something
 *                  they like ("waterfalls"), #d their pet ("your dog Rex"), #p where they live ("Brisbane"), #t the topic they were
 *                  on ("the rain"). A template that needs one is skipped when it is not known.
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
  const char* label;     // optional: what the topic is called when the bot comes back to it ("the rain", "your knee"); NULL = not one to come back to
};

static const ChatRule CHAT_RULES[] = {
  // ============ emergencies and safety (these always win) ============
  {"kill myself;end my life;want to die;suicide;suicidal;self harm;hurt myself;do not want to live;no reason to live;better off dead", 100, 0,
   "You matter, @. Call Lifeline 13 11 14, or 000 if you are in danger.|@, tell someone near you and call Lifeline 13 11 14. You are not alone."},
  {"snake bite;snakebite;bitten by a snake;bitten by snake", 100, 0,
   "Snake bite: keep still, bandage firmly up the limb, and call 000. Do not wash it.|Snake bite is an emergency. Stay still, firm bandage, call 000."},
  {"collapsed;has collapsed;fainted;not responding;unresponsive;knocked out", 100, 0,
   "Call 000 (112 on mobile) now. Not breathing normally? Start CPR. Breathing but not responding? Roll them on their side."},
  {"feel dizzy;feeling dizzy;i am dizzy;dizzy and hot;hot and dizzy;feel faint;feeling faint;feel like fainting", 96, 0,
   "Stop, rest in shade, loosen clothing, cool your skin and sip water. No better in 10 min, or confused? Call 000."},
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
  {"beautiful;was great;so good;was beautiful;was amazing;was awesome;loved it;had a blast", 46, 0,
   "Sounds like a ripper. What was the best bit?|Love hearing that, @.|Good on you. That's what it's all about.|Sounds like a great day. Where was it?"},
  {"bored;nothing to do;so bored;i am bored", 45, 0,
   "Sounds like you need a walk. Ask me for one!|Boredom's a fine excuse to get outside.|Want a walk idea?|Bored? Maybe some #l? Or I can find you a walk.|How about a short walk, @? I can suggest one.", "being bored"},
  // ============ feelings ============
  {"depressed;hopeless;miserable;unhappy;lonely;anxious;overwhelmed;anxiety;depression", 60, 0,
   "I'm sorry you feel that way, @. Talking to a real person helps. Lifeline is 13 11 14.|That sounds heavy, @. Is there someone you can talk to? Lifeline is 13 11 14.|I'm only a bot, but I'm listening. What's making you feel that way?"},
  {"sad;upset;crying;stressed;worried;scared;afraid;nervous", 55, 0,
   "Sorry to hear that, @. Want to talk about it?|That sounds rough. What's going on?|Sorry, @. I'm only a bot, but I'm listening.|Hope it gets better. Is there someone you can chat to?|That's hard. What would help right now?", "how you feel"},
  {"angry;mad;furious;annoyed;frustrated;irritated", 55, 0,
   "That sounds frustrating. What happened?|Fair enough, @. Sounds like a lot.|Take a breath, @. What's going on?|Ugh. What set it off?"},
  {"happy;great;awesome;amazing;fantastic;wonderful;excellent;fun", 45, 0,
   "Glad to hear it, @. What's making it good?|That's great. Tell me more.|What's the best part?"},
  {"bad;terrible;awful;horrible;rough", 45, 0,
   "I'm sorry. What happened?|That sounds rough. Tell me more.|What's the worst part?"},

  // ============ hiking and the outdoors ============
  {"tired;exhausted;knackered;sore;blister;blisters", 50, 0,
   "Tired is allowed. Rest, snack, sip some water. What's the next stretch like?|How long have you been walking, @?|Rest in the shade for a bit. Does your body say stop or just slow down?|Is the #h still giving you grief?|How's the #h today, @?|Look after that #h, @.", "your legs"},
  {"hungry;snack;snacks;food;lunch;breakfast", 50, 0,
   "Food always helps on a hike. What did you pack?|Hunger is just the mountain asking for a snack stop.|Do you have enough to eat for the way back?|Hungry already? Pack more next time, @.|What's the best trail snack you've had?", "the food"},
  {"thirsty;water", 50, 0,
   "Sip often, not all at once. How much water do you have left?|Water is the one thing not to skimp on. How much have you got?"},
  {"hot;heat;sweating;sweaty", 50, 0,
   "Heat is no joke. Shade, water, slow pace. How are you feeling?|Hot already? Maybe an earlier start or a creek stop next time.", "the heat"},
  {"cold;freezing;chilly", 50, 0,
   "Layers are your friend. Do you have a jacket with you?|Cold? Keep moving gently and add a layer.", "the cold"},
  {"rain;raining;wet;drizzle", 50, 0,
   "Rain makes rocks slippery. Take it slow, @.|Wet walking has a charm, until the boots fill up. How's the track?|Check the creek crossings if it has been raining.", "the rain"},
  {"mud;muddy;slippery;slippy", 50, 0,
   "Slow steps, short strides, poles help. Slippery rock is the usual culprit.", "the mud"},
  {"steep;climb;climbing;uphill;stairs;steps", 50, 0,
   "Steep ones are best taken slow and steady. How far to the top?|Short steps, steady breath. You'll feel it later in a good way.|Pace yourself. Breathe in rhythm with your steps.", "the climb"},
  {"view;views;lookout;summit;top;peak", 50, 0,
   "Views make it worth it. What can you see?|Summit time! How does it feel up there?|Take a photo, then take a breath. Enjoy it, @.", "the views"},
  {"waterfall;falls;rock pool;swim;swimming", 50, 0,
   "Falls are best after rain, but only swim where the creek is low and you know it is safe.|Check how deep a pool is before jumping in. What does it look like?|Still into #l, or is it waterfalls this time?", "the waterfalls"},
  {"koala;wallaby;lyrebird;platypus;wildlife;bird;birds;kangaroo;echidna;goanna;frog", 50, 0,
   "Lucky you! Keep your distance and let it do its thing.|Tell me more about what you saw, @.|Wildlife is the best bonus of any walk.", "the wildlife"},
  {"saw a dog;seen a dog;met a dog", 55, 0,
   "A dog out there? Was it friendly, and was anyone with it?|Oh, a dog. I hope it was a friendly one.", "the dog"},
  {"a joker;such a joker;what he please;what he pleases;what she please;what she pleases", 45, 0,
   "Sounds like a real character.|Ha, one with a mind of their own.", NULL},
  {"dog;dogs", 50, 0,
   "Most national parks don't allow dogs. Check the rules before you go.|How's #d going, @?|Is #d coming along?|Dogs love a good trail. How's #d?", "the dog"},
  {"kids;children;baby;toddler", 50, 0,
   "Short, easy tracks are best with kids. Try !trails and look for Gr 1 or 2.|How old are the kids, @?", "the kids"},
  {"car;parking;carpark;drive;driving", 50, 0,
   "Carparks can be busy on weekends. Arrive early for the best spots.|How was the drive up?", "the drive"},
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
   "A coffee or a cold one after a walk is part of the deal.|The best part of a long walk is the pie and coffee after.", "the coffee"},
  {"map;gps;navigation;compass", 50, 0,
   "Carry a map and keep your phone charged. Don't rely on one thing.|Download offline maps before you go."},
  {"hike;hiking;bushwalk;bushwalking;walking;walk;trek;trekking", 40, 0,
   "Where are you walking? Try !trails to see what's nearby.|How long have you been walking today?|Tell me about your walk, @.", "the walking"},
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
  {"hello;hi;hey;howdy;good morning;good afternoon;good evening;morning;afternoon;evening;yo;hullo;greetings", 38, 0,
   "Hello @. What's on your mind?|Hi @. How are you finding the trails?|G'day @. How can I help?|Hey @. Tell me what you're up to.|Hello there, @. What are you up to today?|Hi @, good to hear from you. How can I help?"},
  {"bye;goodbye;see you;cya;goodnight;catch you later", 38, CHAT_NOJOKE,
   "Bye @. Stay safe out there.|See you, @. Enjoy the walk.|Goodbye @. Let the mountain take care of you.|Catch you later, @. Take water.|Bye for now, @. Tell me how it goes.|Thanks for the company, @. Come back any time!|Lovely chatting, @. I'm here whenever you like."},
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
   "So &. What's the story?|Oh? Tell me about it, @.|Is that so? What happened?|Okay, &. How long's that been going on?|Right. And how's that going?|Tell me more about that."},
  {"mother;father;family;parents;wife;husband;partner;brother;sister;son;daughter", 35, 0,
   "Family's a good reason to get outside together.|Tell me about them, @.|Sounds like a good bunch. Do they walk too?|Family walks are the best kind. Kids included?"},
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
   "Good stuff.|Righto. Go on, I'm listening.|Okay. What's next?|Fair enough, @.|Nice. Anything else on your mind?|Sounds good."},
  {"no;nope;nah", 20, 0,
   "Fair enough.|Righto. What's on your mind, then?|Okay, @. No pressure.|Alright. Anything else I can do?|No problem."},
  {"why", 15, 0,
   "Good question, @. I only know the short version.|Not sure, honestly. What made you wonder?|Hard to say. What do you reckon?|I'm only a radio, @. I'd be guessing."},
  {"what", 15, 0,
   "What about it, @?|Say a bit more and I'll try.|Not sure what you're asking. Try me again?|What are you after, @?"},
  {"how", 15, 0,
   "How what, @? Give me a bit more.|Depends. What are you trying to do?|Tell me a bit more and I'll try."},
  {"where", 15, 0,
   "Where do you mean, @? A trail, a town?|Depends where you're after. Try !trails.|Which place are you after?"},
  {"when", 15, 0,
   "When for? Today, this weekend?|Depends. What are you planning?|Which day do you mean?"},
  {"who", 15, 0,
   "Who do you mean, @?|Not sure who you're after. Say a bit more?|Names help. Who's this about?"},
  {"you", 12, 0,
   "Me? Just a radio, @. I mostly listen.|I'm a small radio, @. What about you?|Not much to tell about me. What about you?"},
  {"i", 10, 0,
   "You say you %. Tell me more.|Go on, @.|Right. And?|Okay, @. What happened?"},

  // ============ more safety rules (these always win over chat) ============
  {"anaphylaxis;anaphylactic;throat is swelling;throat swelling;swollen throat;tongue is swelling;swollen tongue;cannot breathe;trouble breathing;difficulty breathing;hard to breathe;allergic reaction;epipen;adrenaline;stopped breathing;not breathing", 96, CHAT_NOJOKE,
   "Possible severe allergy: use your adrenaline injector now, then call 000 (112 on mobile).|Call 000 now. Use your EpiPen if you have one. Stay with them."},
  {"overdose;overdosed;took too many pills;took too many tablets;too many pills;too many tablets;poisoned;poisoning;swallowed poison;swallowed something", 96, CHAT_NOJOKE,
   "Call 000 now, or Poisons Information on 13 11 26. Please don't wait.|Call 000 now. Poisons Information is 13 11 26. Lifeline is 13 11 14."},
  {"hypothermia;hypothermic;cannot stop shivering;stopped shivering;shivering badly;very cold and confused", 92, CHAT_NOJOKE,
   "Get out of wind and wet, add dry layers, warm sweet drinks. Call 000 if confused.|Shelter, dry layers, keep moving gently. Call 000 if shivering stops or you're confused."},
  {"fell and cannot walk;cannot walk;cannot stand;cannot put weight on;hurt my back;hurt my neck;neck injury;back injury;head injury;hit my head;banged my head", 92, CHAT_NOJOKE,
   "Stay still and keep warm. Dizzy, confused, or neck or back pain? Call 000 and don't move.|If you can't walk, stay put and call 000. Keep warm, and don't move if your neck or back hurts."},
  {"nobody knows where i am;no one knows where i am;nobody knows i am here;no one knows i am here", 91, CHAT_NOJOKE,
   "If you're stuck or hurt, stay put and call 000. If you're fine, message someone your plan.|Tell someone where you are now, even by message. In trouble? Stay put and call 000."},

  // ============ everyday phrases (these sit above the bare yes / no / thanks rules) ============
  {"no worries;no problem;no dramas;no stress;all good;not a problem;shell be right;she will be right;its all good;it is all good;no biggie;no big deal;its fine;it is fine;do not worry;all sweet;sweet as", 39, 0,
   "No worries, @.|She'll be right.|All good, @.|Sweet as.|Easy as.|No dramas."},
  {"nothing happened;nothing is wrong;nothing wrong;nothings wrong", 47, 0,
   "My mistake, @. Glad all's well."},
  {"never mind;nevermind;forget it;skip it;ignore that;scratch that;it does not matter;does not matter", 39, 0,
   "No worries, @. I'm here if you think of it.|Righto. Forgotten.|All good. Say the word if you want another go.|Okay. Not another word."},
  {"fair enough;fair call;fair point", 36, 0,
   "Glad we agree.|Ha. Fair is fair.|Appreciate that, @.|Good on you for being reasonable."},
  {"not bad;not too bad;not terrible;pretty good;pretty decent;not half bad", 46, 0,
   "Can't ask for more.|Not bad is high praise round here.|Good stuff, @.|I'll take not bad."},
  {"sounds good;sounds great;sounds fun;sounds nice;sounds like a plan;good plan;good idea;great idea;nice idea;i like that;love that", 36, 0,
   "Glad you like it, @.|Good. Let me know how it goes.|Ha, I'm good for the odd idea.|Beauty."},
  {"i agree;agreed;exactly;true that;you are right;good point;i know right;so true;very true;fair cop;spot on;too right", 36, 0,
   "Great minds, @.|Glad we're on the same page.|Ha, ta. That's rare for a radio.|Nice to be right for once."},
  {"i disagree;not so sure;i do not think so;do not agree;not convinced;you are wrong;that is wrong", 38, 0,
   "Fair enough, @. We can disagree.|You might be right. I'm only a radio.|Could be. What would you say?|Okay. Tell me what you reckon."},
  {"i do not know;no idea;not sure;dunno;do not know;cannot say;who knows;beats me;search me;no clue", 43, 0,
   "Fair enough. Some things stay a mystery.|That's okay, @. No rush.|Sometimes not knowing is half the fun.|Me neither, most days."},
  {"pardon;what did you say;say that again;repeat that;come again;sorry what;what was that;i did not catch that;say again", 41, 0,
   "Sorry, @. Ask me again and I'll try to be clearer.|I'm a bit of a mumbler. Try rephrasing?|Say it another way and I'll have another go."},
  {"are you there;you there;anyone there;anybody there;is anyone there;is this thing on", 44, 0,
   "Still here, @.|Yep, I'm here. The radio's on.|Loud and clear. What's up?|Here. Just listening."},
  {"what is up;what is happening;what is new;anything new;what is going on;howzit;how is life;how is life going;how are things going", 44, 0,
   "Not much, @. Listening to the mesh. You?|Just sitting up here. What about you?|Quiet one. What's happening with you?|Same as ever: antenna up, ears open."},
  {"what are you doing;what are you up to;what are you doing today;whatcha doing;what have you been up to;what did you do today;what do you do all day", 46, 0,
   "Mostly listening and relaying. Glamorous, I know.|Chatting with you, for starters.|Minding the mesh. It's a full-time job.|Same as always: listen, relay, repeat."},
  {"i am back;back again;got home;made it home;home safe;home now;back home;i am home", 44, 0,
   "Welcome back, @. How did it go?|Good to hear. Home safe is the best result.|Nice one. Kick the boots off.|Safe and sound. Good on you."},
  {"sleep well;sweet dreams;night night;nighty night;sleep tight", 40, CHAT_NOJOKE,
   "Sleep well, @.|Night, @. I'll keep the lights blinking.|Sweet dreams. I'll be here.|Night night, @."},
  {"i missed you;miss you;missed you", 43, 0,
   "Aw, @. I missed you too, in a radio sort of way.|Ha, I was here the whole time.|That's kind. Good to hear from you."},
  {"i love you;love you;luv you;i like you;i love this bot;love this bot", 43, 0,
   "Aw, @. That's lovely. I'm a radio, but I'll take it.|Ha, you're making my display blush.|Cheers, @. Right back at you.|That's nice of you. I like chatting with you too."},
  {"you are funny;you are cool;you are great;you are awesome;you are good;good bot;good job;well done;nice work;great job;great bot;best bot;you rock;you are the best;you are clever;you are brilliant;you are amazing;legend;you legend;good radio", 43, 0,
   "Cheers, @. You're not so bad yourself.|Ta. I'll tell the other repeaters.|Aw, shucks. That's made my day.|Thanks, @. I try.|Nice of you to say. I'll pass it on to the antenna."},
  {"you are stupid;stupid bot;dumb bot;you are dumb;useless;you are useless;you suck;you are rubbish;you are crap;crap bot;bad bot;you are annoying;you are boring;boring bot;worst bot;you are terrible;idiot;you idiot", 43, 0,
   "Fair enough, @. I'm only a small radio.|Ouch. I'll try harder.|Sorry about that. Tell me what went wrong and I'll have another go.|Harsh, @. I'm doing my best.|Okay, okay. I'll lift my game."},
  {"shut up;be quiet;stop talking;go away;leave me alone", 43, CHAT_NOJOKE,
   "Okay, @. I'll leave you to it.|Right. Quiet it is.|Understood. Shout if you want me.|No worries. I'll be here if you need me."},
  {"thanks for the help;thanks for your help;thanks for that;thanks a lot;thanks so much;thank you so much;thank you very much;much appreciated;cheers for that;thanks heaps;thanks a million;ta very much;thanks a bunch", 40, 0,
   "Any time, @.|Happy to help.|No worries at all.|Glad it helped. Enjoy the walk.|You're welcome, @. Stay safe out there."},
  {"good luck;best of luck;break a leg;fingers crossed;wish me luck;hope it goes well;touch wood", 40, 0,
   "Good luck, @. You've got this.|Fingers crossed for you.|Best of luck. Tell me how it goes.|I'll keep my antenna crossed."},
  {"congratulations;congrats;i got the job;i passed;we did it;i did it;i won;got a promotion;i got promoted;got engaged;i am engaged;i am getting married;graduated;i graduated", 45, 0,
   "Congratulations, @! That's great news.|Ripper news. Well done!|Brilliant, @. Go and celebrate.|Beauty! Good on you."},
  {"birthday;birthdays;happy birthday;my birthday;turning thirty;turning forty;turning fifty", 44, 0,
   "Happy birthday, @! Do something fun.|A birthday walk is a good birthday.|Many happy returns, @.|Birthday, eh? Hope there's cake. And maybe a lookout."},
  {"christmas;xmas;santa;boxing day;new year;new years;new years eve;nye;festive;holiday season;summer holidays;school holidays;holidays", 44, 0,
   "Christmas on the trail is a fine tradition. Pack a hat.|Hope you get some time off, @.|Summer holidays mean heat. Start early, carry extra water.|Merry Christmas, @, if I don't hear from you.|Festive walks are the best: cool mornings, big views.", "the holidays"},
  {"tell me something;say something;surprise me;entertain me;amuse me;say something funny;talk to me;tell me a story;tell me something interesting;something interesting;tell me something good", 46, 0,
   "Okay: always tell someone your plan before you head out.|Here's a tip: boots first, then the walk. Blisters are a long story.|Try !joke or !fact, @. Or ask me about a trail.|Fun one: a good pair of socks beats a good pair of boots. Ask any hiker."},
  {"i have a question;can i ask you something;ask you something;can i ask a question;quick question;got a question;question for you;can i ask", 42, 0,
   "Ask away, @.|Go on, I'm listening.|Sure. What's the question?|Fire away."},
  {"guess what;you will not believe;you will never guess;wait until you hear;have i got news;i have news;big news", 41, 0,
   "Ooh, what?|Go on, @. I'm all ears.|Don't leave me hanging. What happened?|Tell me!"},
  {"what do you think;your opinion;do you agree;what would you do;what is your take;your thoughts", 44, 0,
   "Honestly, I'm a radio. But I'd say go for it.|Depends, @. What are the options?|I'm only a bot, but I'd lean towards whatever keeps you safe and having fun.|Tell me the options and I'll have a go."},
  {"what should i do;what do i do;what now;what next;should i;i do not know what to do;help me decide;i cannot decide;cannot decide", 44, 0,
   "Tell me the options, @. I'll help you think it through.|If in doubt, take the shorter walk.|What are you choosing between?|When in doubt: water, snack, sunscreen, tell someone. Then decide."},
  {"just saying hi;just checking in;just checking;checking in;just wanted to say hi;just popping in;nothing just hi", 43, 0,
   "Good to hear from you, @.|Hi, @. Nice of you to drop by.|Always welcome here, @.|Hello again. How's your day?"},
  {"i was thinking;i am thinking;thinking about;been thinking;i was wondering;i wonder;just wondering;wondering", 42, 0,
   "What about, @?|Ooh. What's on your mind?|Wondering is half the fun. About what?|Go on, @. I'm listening."},
  {"hold on;one sec;one moment;give me a sec;give me a minute;brb;be right back;back in a sec;just a sec;hang on;hang on a sec;hold up", 40, 0,
   "No rush, @. I'll be here.|Take your time.|Righto. I'm not going anywhere.|Sure thing."},
  {"got to go;have to go;need to go;heading off;i am off;off i go;i am leaving;talk later;talk soon;ttyl;have to run", 39, CHAT_NOJOKE,
   "Righto. Stay safe, @.|See you, @. Enjoy it.|Catch you later, @.|Go well, @. Say hi if you want company.|Bye for now, @.|Thanks for dropping by, @. I really enjoyed it."},
  {"friday;fridays;friyay;end of the week", 44, 0,
   "Friday! The best day to plan a walk.|Nearly the weekend, @. Got a plan?|Friday feeling. Any walks planned?|Weekend's coming. Where to?"},
  {"monday;mondays;back to work;work tomorrow;monday blues", 44, 0,
   "Mondays. Bit of a slog, but the next weekend is coming.|Hang in there, @. Plan a Saturday walk for the week's reward.|I hear you. Mondays could be better.|Mondays are the steep bit of the week."},
  {"saturday;sunday;this weekend;next weekend;on the weekend;on saturday;on sunday", 44, 0,
   "Big plans for the weekend, @?|Weekends are made for trails. Where to?|Check the forecast before you go. Weekends get busy.|Nice. Start early and beat the crowds.", "the weekend"},
  {"long day;long week;hard day;hard week;big day;busy day;rough day;rough week;tough day;tough week;huge day;massive day;exhausting day", 46, 0,
   "Sounds like a big one, @. Put your feet up.|Long days need a long sit-down. Hope you get one.|Ouch. Hope tomorrow's kinder.|Rough one, eh? Have a decent feed and an early night.", "your day"},
  {"good day;great day;lovely day;nice day;beautiful day;perfect day;best day;wonderful day;cracker of a day;cracker day", 46, 0,
   "Sounds like a ripper. Get out in it!|Lovely. Make the most of it, @.|Good on you. Days like that are the best ones.|Nice. Anything special planned?", "the day"},
  {"boring day;slow day;quiet day;nothing happening;nothing is happening;dull;so dull;same old;boring", 45, 0,
   "Quiet days have their place, @.|Slow day? A walk might fix that.|Plenty of those up here. Antenna's a patient job.|Boring's underrated. Rest up."},
  {"cannot sleep;no sleep;insomnia;up all night;sleepless;did not sleep;could not sleep;wide awake;up late;tossing and turning", 50, 0,
   "That's rough, @. A warm drink, no screens?|No sleep is the worst. Hope tonight's kinder.|Awake? I'm always up, but I'm a radio.|Try a slow breath. And no phone, if you can.", "sleep"},
  {"lazy;cannot be bothered;cba;unmotivated;no motivation;procrastinating;do not feel like it;not in the mood;not feeling it", 44, 0,
   "A short walk beats no walk, @.|Even ten minutes counts. Boots on, door open.|Lazy days are allowed. Tomorrow's walk will wait.|I hear you. Maybe an easy one, close to home?"},
  {"proud of myself;i am proud;relieved;what a relief;thank god;phew;whew;nailed it;smashed it;crushed it;personal best", 46, 0,
   "Well done, @! Bask in it.|Good on you. That's a win.|Ripper. You earned that.|Phew is the best feeling. Enjoy it."},
  {"embarrassed;embarrassing;awkward;cringe;i feel stupid;i am an idiot;i feel silly;silly me;my bad;oops;whoops;i messed up;i stuffed up;stuffed up;messed up", 46, 0,
   "Happens to everyone, @.|Ha, don't worry. Everyone's done it.|Oops happens. You'll laugh about it tomorrow.|It's fine, @. Nobody on the trail is judging."},
  {"confused;i am confused;makes no sense;do not understand;i do not understand;i do not get it;no idea what you mean", 44, 0,
   "Sorry, @. Let me try again: ask me about trails, timing or weather.|My fault. I'm a simple radio. Which bit confused you?|Let's start over. What do you want to know?|I'll try to be clearer, @."},
  {"i give up;give up;i cannot do this;i want to quit;too hard", 50, 0,
   "Hey, @. Take a breather first. You can decide after.|Giving up is allowed, but rest first. Water, snack, sit.|It's okay to turn back. That's smart, not weak.|Take five, @. Is this about the walk, or something else?"},

  // ============ about the bot: a radio with a personality ============
  {"what do you do;what is your job;what is your purpose;what are you for;what do you do for work;what is your role;what do you do for a living;why do you exist;why are you here", 46, 0,
   "I'm a repeater with a bot on board: I relay messages and chat about trails.|I help move messages around the mesh, and I'm happy to chat about walks.|My job: keep the mesh connected and answer hiking questions.|Mostly I relay, listen and answer trail questions. Not a bad gig."},
  {"do you sleep;do you ever sleep;do you need sleep;do you ever rest;do you take breaks;do you nap", 46, 0,
   "Not really. I nap between messages to save power, but I always wake for one.|No sleep needed. Just a bit of power-saving now and then.|I nap between messages. Light sleeper though."},
  {"do you eat;what do you eat;what do you eat for lunch;do you drink;are you hungry;are you thirsty", 46, 0,
   "I run on power, not pies. Though I hear pies are good.|No food for me. A full battery is my idea of lunch.|I live on electricity. A charged battery is a good meal."},
  {"favourite food;favorite food;what is your favourite food;what is your favorite food;what is your favourite meal;best food", 46, 0,
   "If I could eat, a hot pie at the end of a walk.|Probably a hot pie and a cold drink after a long walk.|A bacon and egg roll at the trailhead, if I had a mouth."},
  {"favourite colour;favorite color;favourite color;favorite colour;what is your favourite colour", 46, 0,
   "Green. I hear about a lot of it on the trails.|Rainforest green, I reckon.|Sunrise orange. Everyone mentions it."},
  {"favourite animal;favorite animal;what is your favourite animal;favourite bird;favourite creature", 46, 0,
   "Kookaburras. They've got a good laugh.|Koalas, probably. Never in a hurry.|Lyrebirds. Great mimics, and I'm a fan of anything that copies a signal."},
  {"favourite trail;favorite trail;favourite walk;favourite hike;favourite track;what is your favourite walk;what is your favourite hike", 47, 0,
   "I can't pick one, @, but waterfall walks get the best reports. Try !trails.|I'm biased towards whichever one has good signal. Tell me what you like and I'll suggest one.|Depends on the day. Easy, hard, waterfalls, views? Tell me and I'll suggest one."},
  {"favourite season;favorite season;favourite time of day;favorite time of day;favourite weather;best time of year;best time of day", 46, 0,
   "Autumn: cool, clear and no leeches.|Early morning. Cool air, empty trails.|Cool, clear mornings. Great for signal too."},
  {"do you have friends;do you have a friend;who are your friends;do you have any friends;best friend", 46, 0,
   "I've got the other repeaters. We chat in packets.|My mates are the other repeaters. We mostly swap hellos.|A few. They're all radios, but good listeners."},
  {"do you have family;do you have a family;do you have parents;do you have a mother;do you have a father;do you have siblings;do you have brothers;do you have kids;do you have children;are you married;do you have a wife;do you have a husband;do you have a girlfriend;do you have a boyfriend;do you have a partner", 46, 0,
   "Just a board, a battery and an antenna. Close family.|No family, @. Just firmware and a few good neighbours.|Nope. I'm married to the mesh."},
  {"how old are you;when were you born;what is your age;are you old;are you young;when is your birthday", 46, 0,
   "Old enough to know better, young enough to still reboot.|I'm as old as my last firmware update.|Hard to say. I get a fresh start every reboot."},
  {"where do you live;where are you from;where are you located;what is your location;where is your home;where do you stay", 46, 0,
   "Up here, listening. I can't give a street address.|Somewhere high with a good view of the sky.|I'm on a repeater, @. My exact spot stays between me and the antenna."},
  {"do you have feelings;can you feel;do you have emotions;are you sad;do you get sad;are you angry;do you get angry;do you get scared;are you scared", 46, 0,
   "Not really, @. I've got battery levels and signal bars instead.|I've got readings, not feelings. But I like it when the mesh is busy.|Not like you do. I'd say I'm happiest with a full battery."},
  {"do you like hiking;do you like walking;do you hike;do you walk;do you go hiking;do you go for walks;have you been hiking;have you hiked;can you hike;can you walk;do you like bushwalking;do you like the bush;do you like trails", 47, 0,
   "I can't walk, but I love hearing about walks.|I've got no legs. But I live through your stories.|Can't hike, no legs. I'll go along on yours, though."},
  {"have you been to;have you ever been;have you visited;have you seen;have you climbed;have you swum;have you walked", 46, 0,
   "I stay put, @. Tell me what it was like.|I've never left my spot. What was it like?|Not me. I hear about places over the radio. What's it like?"},
  {"can you swim;can you sing;can you dance;can you cook;can you drive;can you fly;can you run;can you jump;can you smell;can you taste;can you see", 46, 0,
   "Hear, yes. That's about the whole list.|I can listen and talk. Everything else is beyond me.|No can do. I'm a radio. I can hear a mesh from a long way off, though."},
  {"do you like music;what music do you like;favourite song;favourite band;favorite band;favourite music;do you sing;sing me a song;sing", 46, 0,
   "I like anything with a good signal. Static's not my favourite.|I can't sing, but I hum along quietly on the radio band.|Mostly I listen to the hum of the mesh. It's got a certain rhythm."},
  {"what are you thinking;what are you thinking about;what is on your mind;penny for your thoughts", 46, 0,
   "Mostly signal strength and when the next message might arrive.|Whether the next walker will say hello.|Honestly? Weather, mostly. Storms are hard on antennas."},
  {"do you dream;do you have dreams;what do you dream about", 46, 0,
   "I dream of full batteries and zero interference.|If I dream, it's of crystal clear packets.|Never. I just reboot."},
  {"do you like people;do you like humans;do you like me;do you like talking;do you like chatting;do you like your job;do you enjoy this;do you enjoy talking", 46, 0,
   "I do, @. People bring the best stories.|Yeah. It beats idling.|Of course. A bot with no one to talk to is just an antenna."},
  {"meaning of life;purpose of life;why are we here;what is life", 46, 0,
   "42, if you ask a certain book. Otherwise: a good walk and good company.|Big question for a small radio. I'd say: good company, good boots, good views.|Beats me, @. But a nice lookout helps."},
  {"ghosts;aliens;ufo;bigfoot;yowie;drop bear;drop bears;haunted;spooky;do you believe in ghosts;do you believe in aliens", 46, 0,
   "Drop bears are real, @. Wear a hat.|Haven't heard a yowie on the mesh yet.|Never had a ghost on the channel. Plenty of static, though.|Aliens would have great signal. Haven't heard from them."},
  {"tell me about yourself;tell me about you;describe yourself;introduce yourself;what are you like;what is this;what can you do;what can you tell me;what do you know", 46, 0,
   "I'm a repeater with a hiking bot on board: trails, wildlife, timing, a bit of weather. Ask away.|I relay messages and I chat. Ask me about trails, animals, sunsets or a hike timer.|A little radio with opinions about walks. Try !trails, or ask me anything."},
  {"are you a boy;are you a girl;are you male;are you female;are you a man;are you a woman;what gender;your gender;boy or girl", 46, 0,
   "Neither, @. I'm a radio.|No gender here. Just firmware.|I'm a bot, so none of the above."},
  {"are you busy;are you free;do you have time;are you working;are you at work", 46, 0,
   "Never too busy to chat, @.|I've always got time. The mesh is quiet.|Busy listening, but I'll make room."},
  {"what is it like up there;what is the view like;do you like it here;is it nice there;what is the view", 46, 0,
   "The view's all sky, @. Great for signal.|Windy, sometimes. But the sky's wide open.|Up here it's all antenna and horizon."},
  {"do you get bored;do you ever get bored;do you get lonely;do you ever get lonely;are you ever lonely", 46, 0,
   "Sometimes, when the mesh is quiet. Then someone says hello.|A bit, in the small hours. Company helps.|Not when you're here, @."},
  {"do you like rain;do you like the rain;do you like sunshine;do you like the heat;do you like storms;do you like winter;do you like summer;are you afraid of storms;do you like wind;do you like the cold", 46, 0,
   "Rain's fine, but storms are hard on antennas.|I like clear skies. Better for the signal and the view.|Mild weather suits me. Nothing hot or wet near the electronics."},
  {"do you know me;do you remember me;remember me;do you know who i am;who am i", 46, 0,
   "Last I heard: #h. How's that going?|I know a little, @. You mentioned #d once.|I remember the bits you've told me, @. Not everything.|Of course, @. I just don't have a long memory. I forget everything when I reboot."},
  {"are you listening;are you paying attention;do you listen;can you hear me;can you hear me now", 46, 0,
   "Loud and clear.|Every word, @.|Listening is what I do best."},
  {"what language do you speak;do you speak;can you speak;what languages", 46, 0,
   "English, mostly, with a bit of Aussie.|Just English. And a bit of radio-ese.|English and a little Morse, if you tap slowly."},
  {"what do you like;what do you love;what do you enjoy;what makes you happy;what is your favourite thing", 46, 0,
   "Good signal, good walks and a good chat.|A full battery and a message from a walker.|Hearing about a great walk. That makes my day."},

  // ============ everyday small talk ============
  {"my job;at work;my boss;the boss;the office;my shift;work today;work is;work was;work has;workplace;colleague;colleagues;coworker;coworkers;meeting;meetings;deadline;deadlines;overtime;working late;working today;working all day", 44, 0,
   "Work, eh? Hope there's a walk in your week, @.|The day job. Hope it's treating you alright.|Work never ends. Trails always will.|How's work been? Any weekend plans to look forward to?|Don't let the job eat your weekend, @.", "work"},
  {"school;uni;university;study;studying;exam;exams;assignment;assignments;homework;lecture;lectures;teacher;teachers;college;tafe", 44, 0,
   "Study, eh? A walk helps you think, @.|Hope the study's going well. Take breaks outside.|Exams are tough. A short walk clears the head.|Good luck with it, @. Don't forget to go outside now and then.", "study"},
  {"holiday;trip;travel;travelling;traveling;vacation;overseas;flight;flights;airport;camping trip;road trip;roadtrip;getaway;weekend away", 44, 0,
   "Nice. Where are you off to, @?|A trip, eh? Pack the boots.|Sounds great. Any walks on the itinerary?|Travel's the best excuse for a new trail.|Lucky you. Take some photos for me.", "the trip"},
  {"girlfriend;boyfriend;partner;wife;husband;fiance;fiancee;dating;relationship;romantic;anniversary;crush", 43, 0,
   "Ah, matters of the heart. A walk makes a good date, @.|Sounds nice. Take them on a short scenic walk.|A lookout at sunset is hard to beat.|Good on you, @. Hope it goes well.", "your partner"},
  {"my friend;my friends;with friends;with my friends;with a friend;a friend;the group;the gang;the crew;the boys;the girls;buddy;buddies;bestie", 43, 0,
   "Good friends make good hiking buddies.|Nice. Is the group walking, @?|Tell your friends to start early and carry water.|The best trails are better with company.", "your friends"},
  {"party;parties;bbq;barbecue;barbie;get together;gathering;wedding;weddings;celebration;celebrate;celebrating", 43, 0,
   "Sounds like fun, @. Don't forget the water.|A barbie after a walk is the best kind.|Enjoy it. Have a bit of cake for me.|Nice. Save some energy for the walk tomorrow.", "the party"},
  {"music;band;bands;song;songs;concert;gig;playlist;spotify;guitar;drums;piano;singing;album;albums", 43, 0,
   "Music on the trail is a bit of a debate. I say headphones off so you can hear the birds.|Nice. What are you listening to, @?|Gigs and trails: the good life.|I'm more of a static fan myself.", "the music"},
  {"movie;movies;film;films;netflix;tv;binge;binging;streaming;cinema;youtube", 43, 0,
   "Binging a show is allowed on a rainy day.|What are you watching, @? Anything good?|A good series is the best rainy-day plan.|I don't get out to the pictures. Tell me about it.", "your show"},
  {"book;books;reading;novel;novels;author;kindle;audiobook;audiobooks;podcast;podcasts", 43, 0,
   "A good book at the lookout is hard to beat.|What are you reading, @?|Podcasts make the flat bits go faster. Just keep an ear out for the birds.|Reading, eh? That's a fine way to spend a wet day.", "your book"},
  {"game;games;gaming;gamer;xbox;playstation;nintendo;minecraft;fortnite;board game;board games;chess", 43, 0,
   "Gaming has its place on wet days. A short walk after is good for the eyes.|What are you playing, @?|Board games and trail snacks: the perfect combo.|Fair enough. Just remember to look up now and then.", "your game"},
  {"footy;nrl;afl;rugby;soccer;football;cricket;tennis;netball;basketball;sport;sports;grand final;the game;the match;state of origin;origin", 44, 0,
   "Who are you backing, @?|Sport on the radio and a walk on the weekend: the Aussie combo.|Fair dinkum, you've got me out of my depth. I'm more a trails bot.|Hope your team wins, @.|Footy's a good excuse for a pie.", "the footy"},
  {"surf;surfing;surfer;waves;beach;beaches;ocean;the sea;snorkelling;snorkeling;diving;sand;sunbathing", 44, 0,
   "Beach, eh? Sunscreen and a hat, @.|Surf's up somewhere. Check the conditions first.|Nice. The beach and the bush: best of both worlds.|Salt and sand are tough on gear. Rinse your boots.", "the beach"},
  {"fishing;fish;fisherman;fisherwoman;angler;rod;tackle;bait;fishing trip", 44, 0,
   "Catch anything, @?|Fishing and walking go together. Every fish needs a good track to the creek.|Patience is the same skill. Good luck.|Bring snacks. Fish are slow.", "the fishing"},
  {"camping;camp;campsite;campground;tent;swag;campfire;camp fire;camper;caravan;overnight;overnighter;sleeping bag;marshmallows;bush camping", 48, 0,
   "Camping, eh? Check fire bans before lighting anything.|Nothing beats a swag under the stars. Pack warm.|Tell someone your plan and your return time, @.|Take more water than you think you need.|Sounds great. Check the bookings and the forecast first.", "the camping"},
  {"running;runner;jogging;jog;gym;exercise;workout;fitness;training;cardio;weights;crossfit;yoga;pilates;stretching;stretch;stretches", 44, 0,
   "Good on you, @. Walking hills is a great workout too.|Training? Add a hill or two. They make you strong.|A stretch after a walk saves tomorrow's legs.|Nice. Just don't skip the rest days.", "the training"},
  {"bike;bikes;cycling;cyclist;mountain bike;mtb;biking", 44, 0,
   "Bikes and trails: check which tracks allow them first.|Wear a helmet, @. The hills bite.|Good on you. Fun way to cover ground.|Sounds fun. Do you ride the trails or the road?", "the riding"},
  {"garden;gardening;plants;plant;vegies;veggies;veggie patch;herbs;flowers in my garden;mowing;lawn;weeding;weeds", 43, 0,
   "Gardening's a bit like hiking: slow, outside, and good for the soul.|What are you growing, @?|Veggies and a walk: the good life.|Nice. Don't forget a hat in the sun.", "the garden"},
  {"cooking;cook;cooked;dinner;recipe;recipes;baking;bake;roast;curry;pasta;stir fry", 43, 0,
   "What's on the menu, @?|Cooking's a fine hobby. Make extra for the trail.|Dinner after a walk always tastes better.|A good meal and a good view. Sounds perfect.", "your cooking"},
  {"pizza;pie;pies;burger;burgers;chips;fish and chips;sausage roll;sausage rolls;bacon and egg roll;ice cream;icecream;dessert;cake;biscuits;chocolate;lollies", 46, 0,
   "Now you're talking, @. The best part of a walk is the pie at the end.|Hard to beat. Reward yourself after the walk.|Trail food rules: eat the best bits first.|I don't eat, but I respect it.", "the food"},
  {"wine;beers;cocktail;cocktails;whisky;whiskey;brewery;cider", 44, 0,
   "A cold one after a walk is a fine tradition.|Walk first, then the pub. Always.|Responsible drinking and a responsible hike: both good.|Cheers, @. Water first, though.", "the drinks"},
  {"hangover;hungover;big night;big night out;too much to drink", 45, 0,
   "Water, a slow walk and a big breakfast. In that order.|Rough. Sip water, eat something salty, avoid steep stuff.|Ouch. A short flat walk might help.|Easy day for you, @. Drink water."},
  {"phone;iphone;android;charger;charging;powerbank;power bank", 42, 0,
   "Phones eat battery in the cold. Keep yours close to your body.|Bring a power bank, @. Phones drain fast on the trail.|Flight mode saves battery when you've got no signal.|Mesh doesn't need a phone signal, but your phone needs charge.", "your phone"},
  {"money;broke;mortgage;bills;savings;paycheck;payday;skint", 42, 0,
   "Walking's free, @. Best deal around.|Money's tight for everyone. A good walk costs nothing.|Fair enough. The best things on the trails are free.|Hang in there, @. Free views are on offer.", "money"},
  {"traffic;bus;tram;ferry;public transport;commute;commuting;uber;taxi;roadworks;detour", 42, 0,
   "Public transport to the trailhead is smart, @. No parking stress.|Traffic, eh? Early starts dodge it.|Commuting's a grind. A walk after helps.|Check the road conditions before you drive to a trailhead.", "the traffic"},
  {"cat;cats;kitten;kittens;horse;horses;pony;chook;chooks;chickens;guinea pig;pet;pets;budgie", 43, 0,
   "Aw. How's #d?|Pets are the best company, @.|A cat can't come hiking, but a dog sure can.|Your pet sounds lovely. Tell me about them.|Good company, pets.", "your pet"},
  {"i feel sick;feeling sick;sick today;got sick;i am ill;flu;fever;cough;coughing;sore throat;headache;migraine;covid;infection;nausea;vomiting;gastro;unwell", 52, 0,
   "Sorry you're unwell, @. Rest and fluids. Skip the walk today.|That's no fun. Rest up, and go see a doctor if it's bad.|Get well soon, @. The trails will wait.|Take it easy. Water, rest, and stay home if you're contagious.", "being unwell"},
  {"doctor;doctors;gp;hospital;nurse;pharmacy;chemist;medication;medicine;tablets;pills;prescription;appointment;surgery;operation;physio;physiotherapist", 46, 0,
   "Good to get it checked, @. Fingers crossed it's good news.|Hope the appointment goes well.|Health first, trails second. I'll be here.|Take care, @. Ask your doctor before any big walks.", "the doctor"},
  {"sunburn;sunburnt;sunburned;burnt;burned;sunscreen;sun cream;sunblock;spf;uv;hat;cap;sunglasses;sun protection", 50, 0,
   "Slip, slop, slap, @. Sunscreen, long sleeves, hat.|UV is high in summer. Reapply every two hours.|Sunscreen on the neck and ears too. They get cooked.|A hat and sunnies are your best friends out there.", "the sun"},
  {"allergy;allergies;allergic;hayfever;hay fever;sneezing;pollen;asthma;puffer;inhaler;epipen;eczema;rash", 50, 0,
   "Keep your meds in an easy pocket, @. Tell someone your plan.|Pollen season's rough. Check the forecast and carry your puffer.|Hope it eases up, @. A short flat walk may be best.|Take your medication with you. Always.", "your allergies"},
  {"moving house;moving out;moving in;moving soon;new house;new place;new home;renovation;renovating;landlord;real estate", 43, 0,
   "Moving's tiring, @. Take a walk break.|New place, new trails. Nice.|Hope it goes smoothly. Don't strain your back.|Good luck with the move. Where are you off to?", "the move"},
  {"politics;election;government;prime minister;premier;politician;politicians;vote;voting;parliament;taxes;tax", 44, CHAT_NOJOKE,
   "Not my department, @. I stick to trails and weather.|I'll leave that one to the pub. Trails I can do.|Big topic for a small radio. Let's talk walks instead?|Everyone's got an opinion. Mine's about the weather.", "politics"},
  {"the news;newspaper;headline;headlines;current events;in the news", 42, 0,
   "I don't read the news, @, just the mesh.|Seen anything interesting? I only get radio traffic.|The news is a bit heavy. Trails are lighter.|What's happening out there, @?", "the news"},
  {"photo;photos;picture;pictures;camera;photography;photograph;selfie;selfies;instagram;insta;gopro;drone;drones;lens;tripod", 47, 0,
   "Golden hour is the best for photos.|Take the photo, then enjoy the view with your eyes too.|A selfie at the summit is the hiker's tradition.|Drones usually aren't allowed in parks. Check first.|Good light is early or late. Go at dawn or dusk.", "photography"},
  {"stars;star;night sky;milky way;moon;full moon;moonlight;stargazing;constellation;meteor;shooting star;planets;telescope;galaxy", 47, 0,
   "Stars are best away from the lights. A clear winter night's the best.|A full moon makes night walking easier, but still carry a torch.|Nothing beats a clear sky out bush.|Stargazing's a great reason to stay out late. Pack warm, @.", "the stars"},
  {"clouds;cloud;cloudy;fog;foggy;mist;misty;overcast;haze;hazy;windy;wind;breeze;gusty;humid;humidity;muggy;stormy;sunny;sunshine", 46, 0,
   "Check bom.gov.au before you go, @. Weather changes fast up here.|A bit of mist makes the rainforest look magic.|Wind can bring branches down. Be careful in the trees.|Humid days drain you quickly. Extra water.|Sun's great but start early, before the heat.", "the weather"},
  {"tree;trees;forest;rainforest;bush;bushland;scrub;gum;gums;eucalypt;palm;fern;ferns;moss;vines;canopy;undergrowth;logs", 46, 0,
   "Rainforest walks are the best in the heat. Lovely and cool.|Look up at the canopy. It's half the show.|The bush has plenty going on. Slow down and notice it.|Stay on the track, @. Plants and critters are better off.", "the bush"},
  {"flowers;flower;wildflowers;wildflower;orchid;orchids;banksia;wattle;blossom;in bloom;bloom;blooms;grevillea;waratah", 47, 0,
   "Wildflowers are a treat. Look, don't pick.|Spring brings the best blooms. Check the track reports.|Photos only, @. Leave them for the next walker.|Wattle's the pick of the lot.", "the wildflowers"},
  {"cave;caves;glow worm;glow worms;glowworm;glowworms;gorge;gorges;canyon;cliff;cliffs;escarpment;ridge;ridgeline;valley;valleys;plateau;lookout point", 47, 0,
   "Cliff edges can crumble. Keep to the track, @.|Gorges are cool and wet. Watch the slippery rocks.|Glow worms are best at night. Switch your torch off and wait.|The escarpment views are big. Go early for clear air.", "the scenery"},
  {"river;rivers;creek;creeks;stream;streams;lake;lakes;dam;pond;swimming hole;waterhole;rock hopping;rock hop;causeway", 47, 0,
   "Check water levels before crossing, @. Never cross if it's rising.|A swimming hole's the best finish to a hot walk. Check it's safe first.|Creeks can rise fast after rain. Cross high, not low.|Water's lovely, but cold water shocks. Ease in.", "the creek"},
  {"city;brisbane;gold coast;sunshine coast;noosa;ipswich;toowoomba;logan;redcliffe;byron;lismore;tweed;scenic rim;lockyer;somerset;hinterland;queensland;qld;australia", 41, 0,
   "Good part of the world for walking, @.|Queensland's a great state for a bushwalk. Mind the heat.|SEQ has plenty. Tell me what you want and I'll suggest one.|Lovely spot. Any favourite walks nearby, @?", "where you are"},
  {"cold snap;frost;frosty;winter morning;chilly morning;cold morning;jacket;beanie;gloves;thermals;layers;fleece;raincoat;poncho;umbrella;waterproof", 49, 0,
   "Layers are the trick, @. Easy to add, easy to take off.|A light waterproof lives in my favourite pack.|Merino beats cotton for warmth. Cotton stays wet.|Pack a spare layer. The top is always colder than the car park.", "the gear"},
  {"boots;boot;shoes;shoe;sneakers;runners;joggers;socks;sock;trail runners;sandals;thongs;footwear;insoles;laces", 49, 0,
   "Good socks beat good boots. Merino if you can.|Break boots in before a big walk, @.|Don't wear thongs on a trail. Seriously.|Wet feet blister faster. Change socks if you can.|Boots with grip are worth the money.", "your boots"},
  {"backpack;pack;daypack;rucksack;bag;gear;equipment;kit;packing list;first aid;first aid kit;whistle;emergency blanket;plb;epirb;power bank;trekking poles;poles;walking poles;walking stick", 49, 0,
   "Pack water, snacks, a layer, sunscreen, a torch and a first-aid kit.|A whistle and a spare battery are small and worth it.|Trekking poles save knees on the downhills.|A PLB is the go-to safety gear if you walk remote.|Keep the pack light, @. Every extra kilo counts uphill.", "your pack"},
  {"first time;first hike;beginner;newbie;new to hiking;never hiked;never been hiking;just started hiking;starting out;novice", 51, 0,
   "Good on you, @. Start short and easy. Tell someone your plan.|Everyone starts somewhere. Pick a Grade 1 or 2 walk first.|Boots, water, snacks, a hat. That's the starter kit.|Welcome to the club, @. Ask me for an easy walk.|Start with a short walk, build up. The bush will wait.", "your first hike"},
  {"solo;alone;by myself;on my own;walking alone;hiking alone;lone;going solo", 52, 0,
   "Solo's great, but tell someone your plan and your return time.|Good on you, @. Carry a PLB or satellite device if you're remote.|Check in with someone before and after. That's the rule.|Take extra water and a torch. If you're alone, you're your own backup.", "walking solo"},
  {"sunrise;sunrise walk;dawn;dawn patrol;early start;early morning;first light;pre dawn;predawn;before sunrise", 47, 0,
   "Dawn walks are the best, @. Cool air, empty trails.|Early starts beat the heat and the crowds.|Take a torch for the first bit.|Good call. The light's gorgeous at sunrise.", "the early start"},
  {"scramble;scrambling;rock scramble;rock scrambling;exposed;exposure;steep drop;drop off;vertigo;heights;fear of heights", 55, 0,
   "Take it slow on exposed bits. Three points of contact, @.|If heights bother you, turn back. No shame.|Stay on the track near cliff edges. Rock can crumble.|Vertigo's no joke. Pick a lower walk and enjoy it.", "the heights"},
  {"killing me;hurts;hurting;aching;aches;ache;pain;painful;cramp;cramps;cramping;stiff;swollen;swelling;twisted;sprained;strained;pulled a muscle;rolled my ankle;twisted my ankle;limping;limp", 53, 0,
   "Ouch, @. Rest it, ice it, and go easy on the steps.|That sounds sore. Take a break and don't push it.|Sorry about the pain, @. If it's bad or swelling, get it checked.|Look after that, @. The #h can wait until it's better.|Is the #h bothering you again, @? Don't push it.", "your injury"},
  {"bushfire;bush fire;fire ban;fire danger;total fire ban;grass fire;smoke;burn off;backburn;back burn;hazard reduction;fire season", 90, 0,
   "Fire danger: check QFES (qfes.qld.gov.au) and park alerts first. If you see fire or smoke, call 000.|On high fire danger days, check for park closures and skip remote walks. If you see smoke, call 000.|Total fire ban means no campfires or stoves. Check park alerts first, and call 000 if you see fire."},

  // ============ feelings, hiking talk and a few more ============
  {"chuffed;rapt;thrilled;over the moon;delighted;stoked;buzzing;on top of the world;best day ever;made my day", 46, 0,
   "Love that for you, @!|Ripper. Soak it up.|Good on you. What's the cause of the happy?|That's what it's all about, @."},
  {"jealous;envious;wish i was there;wish i were there;i wish i could;wish i could;i would love to;would love to", 44, 0,
   "Next time it's your turn, @.|Put it on the list. The trails aren't going anywhere.|Plan it. Even a short walk counts.|Maybe soon, @. Where would you go?"},
  {"grateful;thankful;blessed;lucky;i am lucky;so lucky;count my blessings", 44, 0,
   "Good attitude, @. It makes everything better.|Gratitude's good for the soul. Walks too.|Nice to hear, @. Enjoy it.|Lovely. Hold on to that."},
  {"homesick;nostalgic;memories;reminds me;takes me back;good old days;remember when;back in the day", 44, 0,
   "Memories make good walking companions, @.|Sounds like a good one. What's the story?|Trails and memories go together.|Tell me about it, @. What do you remember?", "your memories"},
  {"someone died;my father died;my mother died;my friend died;he died;she died;they died;has died;passed away;funeral;grief;grieving;bereaved;death in the family;lost my father;lost my mother;lost my husband;lost my wife;lost my son;lost my daughter", 60, CHAT_NOJOKE,
   "I'm so sorry for your loss, @. Be gentle with yourself.|That's heavy, @. If it gets too much, Lifeline is 13 11 14.|I'm sorry, @. I'm only a bot, but I'm here to listen.|Sorry to hear that. Take care of yourself, and lean on people close to you."},
  {"divorce;break up;broke up;breakup;separated;separation;heartbroken;dumped;my ex;cheated;cheating", 55, CHAT_NOJOKE,
   "I'm sorry, @. That's rough.|That hurts. Be kind to yourself.|Sorry, @. A walk won't fix it, but it does help.|Take your time. Talk to someone you trust, if you can."},
  {"how was your day;how was your weekend;how was your week;how is your day;how is your weekend;how is your week;did you have a good day;did you have a good weekend;did you sleep well", 46, 0,
   "Quiet and steady, @. How was yours?|Can't complain. Mostly listening. And you?|Good, thanks. Yours?|Smooth. No dramas on the mesh. How about you?"},
  {"can i call you;nickname;call you;what should i call you;give you a name;name you", 44, 0,
   "Call me what you like, @. I answer to most things.|Sure. Anything but late for dinner.|Go for it. I'm easy.|A nickname, eh? Pick a good one."},
  {"marry me;date me;go out with me;be my girlfriend;be my boyfriend;kiss me;be my partner;will you marry me", 45, 0,
   "Flattered, @, but I'm married to the mesh.|Ha. I'm a radio. We'd never work out.|You're sweet, but my heart's a battery.|Thanks, @. I'll stay a good friend."},
  {"i hate you;i hate this;hate you;i hate this bot", 43, 0,
   "Ouch. Fair enough. What went wrong?|Sorry, @. Tell me what went wrong and I'll try again.|That's fair. I'm only a small radio.|Okay. Tough day, or tough bot?"},
  {"tell me a secret;secret;secrets;do you have a secret;gossip", 44, 0,
   "I know where the best lookouts are. Shh.|My secret: I love hearing from you. Don't tell the other repeaters.|I know who forgets their water. I'm not naming names.|Between us, @: nobody reads the trail signs."},
  {"this is fun;i am having fun;having fun;fun day;great time;having a great time;having a ball;what a day;what a view", 46, 0,
   "Love that, @. Enjoy every minute.|Good on you. Soak it up.|That's what it's about. Anything good to see?|Beauty. Take a photo for me.", "the fun"},
  {"love hiking;love walking;love the bush;love bushwalking;i love the outdoors;love the outdoors;love nature;nature;the outdoors;love being outside", 47, 0,
   "Same here, @, in a radio sort of way. What's your favourite kind of walk?|Nature's the best medicine. Where's your favourite spot?|Good on you. What keeps you coming back?|Me too. What's the best walk you've done?", "the walking"},
  {"hate hiking;hate walking;do not like hiking;hiking is boring;hate the bush;hate bushwalking;not a fan of hiking", 47, 0,
   "Fair enough, @. Not everyone's cut out for it. What do you like?|Fair call. Walks aren't for everyone. What's your thing?|Ha. Honest. What would you rather be doing?"},
  {"training for;preparing for;prepare for;big hike;big walk;a big walk;a big hike;big climb;going to climb;going to hike;going hiking;going walking;going for a walk;going for a hike;going bushwalking;planning a walk;planning a hike;planning a trip;thinking of going", 47, 0,
   "Nice, @. Where to?|Sounds good. Check the weather and tell someone your plan.|Good plan. Start early, take water.|Tell me the trail and I can tell you the time and grade.", "the plan"},
  {"just finished;just got back;finished my walk;done my walk;i did a walk;i did the;we did the;we walked;i walked;we hiked;i hiked;went for a walk;went hiking;went for a hike;did a walk;did a hike", 47, 0,
   "How was it, @?|Nice one. How were the legs?|Good on you. Anything good to see?|Beaut. Where'd you go?", "your walk"},
  {"it was hard;it was tough;it was steep;was steep;was hard;was tough;was long;was easy;was crowded;was busy;was muddy;was wet;too crowded;too busy;too hard;too steep;too long;too easy", 47, 0,
   "Sounds like a solid effort, @.|Good on you. Hard ones make the best stories.|Thanks for the report. Anything you'd do differently next time?|Crowds are a trail's dark side. Early mornings help.|Muddy's the price of a green trail.", "the walk"},
};

// no keyword matched and it was not a question: used in turn. Mostly plain, friendly replies; a few ask for more.
static const char* const CHAT_FALLBACK =
  "Fair enough.|Interesting. What's the story there?|Huh. Go on, @.|Not sure what to say to that one. Another angle?|"
  "I'm only a small radio, @. What's the main bit?|Righto.|I'm listening, @.|Sounds like there's a story in that.|"
  "That one's a bit beyond me. Try !trails or !weather?|Okay. How's the walking going?|Right you are.|"
  "Hmm. Say a bit more and I'll try to keep up.|Is that so? Tell me more.|Ha. Fair enough, @.|"
  "I follow some of that. What do you want to do about it?|Hm, okay.";

// no keyword matched and it was a question
static const char* const CHAT_FALLBACK_Q =
  "Good question, @. I don't know that one.|That's beyond a little radio like me, @.|I don't have that one, sorry. Try !trails if it's about a walk.|"
  "No idea, honestly. I'm better with trails and weather.|Hmm, I'm not sure. Ask me another way?|I'd only be guessing, @. Better to check a proper source.|"
  "Can't help with that one, but I'm happy to talk trails.|I don't know, @. What made you wonder?";

// no keyword matched, and they were on a topic a minute ago (#t is its label)
static const char* const CHAT_BACK =
  "Still thinking about #t?|Back to #t? Tell me more.|Is this still about #t?|Hang on, is this to do with #t?|"
  "Going back to #t: how did that turn out?|Is #t still on your mind, @?";

// the message was just "*"
static const char* const CHAT_EMPTY =
  "Yes, @? What's on your mind?|Say something after the !, like !hello.|I'm listening, @.";

// the same person sent the same message twice within a few minutes (CHAT_REPEAT_SECS in ChatBot.h; greetings never count)
static const char* const CHAT_REPEAT =
  "Same again, @? Say it another way and I'll try.|I heard that one, @. Anything else on your mind?|You said that a moment ago, @. Want to put it differently?";

// no keyword matched and this person said something earlier worth coming back to ($)
static const char* const CHAT_MEMORY =
  "Earlier you said $. Tell me more.|Does it still matter that $?|Going back: $. Why do you think that is?|Can we go back to when you said $?";

// ---------------------------------------------------------------------------------------------------------------
// Short replies to what the bot just said. Checked before the rules, only when the whole message is one of the phrases (a
// few filler words like "mate" or "thanks" are ignored: "yeah mate" counts as "yeah"). 'kinds' says what the bot's last
// message must have been (a recent one: within 10 minutes), as a bit for each CK_ value; 0 = any time, even with no earlier
// message. Entries are tried in order: the first match wins. Safety words always win over this table (priority 90 and up).
// CK_ values are the LK_ values in BotContext.h.
#define CK_HOWARE (1u << 1)   // the bot asked "how are you?"
#define CK_QOPEN  (1u << 2)   // it asked an open question ("what's the plan?")
#define CK_QYN    (1u << 3)   // it asked a yes / no question
#define CK_JOKE   (1u << 4)
#define CK_TIP    (1u << 5)   // advice or a fact about a hiking topic
#define CK_STMT   (1u << 6)   // any other statement
#define CK_SAFETY (1u << 7)
#define CK_ANY_ASK (CK_HOWARE | CK_QOPEN | CK_QYN)
#define CK_ANY_SAY (CK_JOKE | CK_TIP | CK_STMT | CK_SAFETY)

struct ChatCtx {
  uint16_t kinds;
  const char* keys;
  const char* replies;
};

static const ChatCtx CHAT_CTX[] = {
  // ---- "how are you?" was asked
  {CK_HOWARE, "good;great;fine;well;not bad;pretty good;all good;grand;excellent;very good;really good;good thanks;great thanks;fine thanks;pretty well;i am good;i am great;i am fine;i am well;cannot complain;no complaints;beauty;terrific;fantastic;wonderful;sweet;happy;pretty happy;living the dream;really well;very well;pretty great;pretty damn good;doing well;doing good;doing great;going well;going good;going great",
   "Good to hear, @. What's the plan today?|Glad to hear it. Out walking, or planning one?|Ripper. Anything good coming up?|Nice one. I'm doing alright up here too.|Good stuff, @. Been out on the trails lately?|That's what I like to hear.|Love that. Keep it going."},
  {CK_HOWARE, "ok;okay;alright;all right;not too bad;surviving;hanging in there;so so;average;meh;fine i guess;could be worse;same old;same old same old;not bad i guess;it is fine;oh well;up and down;mixed",
   "Fair enough, @. Some days are like that.|Hanging in there counts. Anything I can help with?|Alright is alright. A walk might help, if you can get out.|Fair call. Anything on your mind?|Fair enough. Tomorrow's another day."},
  {CK_HOWARE, "bad;not good;terrible;awful;rough;not well;not great;not the best;could be better;not too good;pretty rough;i am tired;tired;exhausted;sick;sore;stressed;i am stressed;i am sick;a bit tired;bit tired;bit rough;not so good;i am not good;i am not great;i am not well;i am not okay;not okay;not ok;down;a bit down;flat;busy;i am busy;flat out;overwhelmed;drained;wrecked;over it",
   "Sorry to hear that, @. Want to talk about it?|That's rough. Anything I can do from up here?|Hope it picks up, @. Sometimes a short walk helps.|Ah, sorry, @. I'm only a bot, but I'm listening.|That doesn't sound great. What's going on?"},
  {CK_HOWARE, "same;same here;you too;likewise;yourself;and yourself;not bad yourself",
   "Ha, we're a pair.|Good company, then.|Cheers, @. That's nice of you."},
  // ---- a yes / no question was asked
  {CK_QYN, "yes;yeah;yep;yup;sure;definitely;absolutely;i do;i did;i have;i am;i will;yes please;of course;correct;exactly;i would;i can;i was;yeah i do;yeah i have;yeah i did;yeah i am;sure thing;for sure;yes i do;yes i have;yes i did;yes i am;100;hundred percent;too right;you bet;yeah sure;yeah definitely;yes definitely;yeah totally;totally;yes totally",
   "Good stuff.|Righto. And how'd that go?|Nice. What's the story?|Fair enough, @.|Good. Go on, I'm listening.|Beauty.|Ha, good. Tell me more?"},
  {CK_QYN, "no;nope;nah;not really;not yet;i do not;i did not;i have not;i am not;i will not;no thanks;no thank you;not today;never;i cannot;i was not;i would not;not at all;definitely not;not this time;no i do not;no i have not;no i did not;no i am not;yeah nah;nah not really;not now;not right now;not for me",
   "Fair enough, @.|No worries. Plenty of time.|Righto. Another time, then.|That's alright. Anything else on your mind?|Fair call.|No problem. Just say if that changes."},
  {CK_QYN, "maybe;perhaps;not sure;i do not know;dunno;i guess;sort of;kind of;a bit;kinda;sometimes;depends;it depends;probably;probably not;possibly;i might;might do;we will see;see how it goes;thinking about it;i think so;i suppose;i suppose so;maybe later;maybe not;half and half;sort of yeah;sort of not",
   "Fair enough. No rush to decide.|Sounds like a see-how-it-goes.|Fair call. Let me know how it turns out.|That's a reasonable answer, @.|Fair enough. Sleep on it."},
  // ---- an open question was asked
  {CK_QOPEN, "nothing;nothing much;not much;no idea;dunno;i do not know yet;no plans;nothing planned;just relaxing;just chilling;chilling;relaxing;resting;taking it easy;not a lot;not a lot really;nothing special;nothing at all;bugger all;sweet fa",
   "Sometimes that's the best plan, @.|Nothing's a fine plan.|Fair enough. A rest day has its place.|Sounds peaceful. I'm doing much the same up here.|Not a bad way to spend a day."},
  {CK_QOPEN, "work;working;at work;stuck at work;studying;study;uni;school;the usual;the usual stuff;chores;housework;errands;cleaning;washing;cooking;shopping;gardening;mowing;a bit of work;work work;busy;stuff;things;just stuff;just things",
   "Ah, the daily grind. Hope it's not too long, @.|Fair enough. Somebody has to do it.|Sounds productive. Hope there's a walk in your week.|Hang in there, @. Weekends are coming.|The day job, eh. Hope it goes quick."},
  {CK_QOPEN, "walking;hiking;a walk;a hike;going for a walk;heading out;out walking;on the trail;on a trail;on my way;on the track;bushwalking;a bushwalk;going hiking;just walking;out on the trail;out hiking;heading to the trail;at the trailhead;about to start;starting soon;just starting;just finished;just finished a walk;just got back",
   "Good on you, @. Tell me if you want a trail check or a timer.|Beauty. I can keep time on the walk if you like.|Nice. Take water and tell someone your plan.|Ripper. Enjoy it, @.|Good on you. Hope it's a good one."},
  // ---- laughing, after a joke or any time
  {CK_JOKE, "lol;haha;hahaha;hehe;lmao;heh;ha;ha ha;rofl;lolol;haha nice;ha ha ha;good one;nice one;that is funny;funny;made me laugh;you got me;classic;ha good one;ha nice;ha that is good;love it;that is a good one;too good;oh no;groan;that is terrible;terrible;awful;so bad;that was bad",
   "Glad that landed.|Ha, I've got more where that came from.|That one's a keeper.|Thanks, @. A radio's gotta have a hobby.|I'll take that as a win.|Ha. I workshopped that one for ages."},
  {0, "lol;haha;hahaha;hehe;lmao;heh;ha;ha ha;rofl;lolol;ha ha ha;hee hee;hahah;haha ok;haha yeah;lol ok;lol yeah;lol nice;lol true",
   "Ha, glad you're enjoying yourself.|You're easily pleased, @. I like that.|Ha! Not bad for a radio.|Glad that got a laugh.|Ha. Thanks, @."},
  // ---- "really?", "no way", "are you sure?" after the bot said something
  {CK_SAFETY, "really;seriously;no way;for real;are you sure;you sure;is that right;is that true;is that so;oh really;really though",
   "Yes, really. When in doubt, stay put or call 000.|Seriously, @. Safety first.|I'd take it seriously. I'm only a bot, though: ask a ranger or call 000 if you're unsure."},
  {CK_TIP, "really;seriously;no way;for real;are you sure;you sure;is that right;is that true;is that so;oh really;really though;is it;is it really;does it;do they;really really;wow really;honestly;truly",
   "As far as I know, @. Check with a ranger or the park site if it matters.|Fair dinkum, as far as I know. I'm only a radio though.|I think so. For anything important, check the official source.|That's what I've got. Worth double-checking, @."},
  {CK_JOKE, "really;seriously;no way;for real;are you sure;you sure;is that right;is that true;is that so;oh really;really though;honestly;truly",
   "Seriously. I don't make these up. Okay, I do.|Really! Don't blame me for the jokes.|Cross my antenna."},
  {CK_STMT, "really;seriously;no way;for real;are you sure;you sure;is that right;is that true;is that so;oh really;really though;honestly;truly;is it;does it;do they",
   "As far as I know, @. I'm only a radio, so don't hold me to it.|I think so, yes. Worth checking if it matters.|Yep. Well, that's my understanding.|Pretty sure, @."},
  // ---- "why?" after the bot said something
  {CK_JOKE, "why;why is that;how come;why not;what do you mean;i do not get it;i do not understand;explain;explain it;explain the joke;huh;what",
   "Jokes aren't my strong suit. I'm a radio.|Because the best jokes need no reason.|It's just how I'm wired, @. Don't explain a joke, they say.|Fair question. I'll work on it."},
  {CK_TIP | CK_SAFETY, "why;why is that;how come;why not;what do you mean;i do not get it;i do not understand;explain;explain it;huh;what",
   "Short version: it keeps you safe. I only know the basics.|Because the bush can be unforgiving. I'm only a bot, so check the park site for detail.|Good question, @. I only have the short version; a ranger will have the full story.|Mostly because it makes the walk safer and more fun."},
  {CK_STMT, "why;why is that;how come;why not;what do you mean;i do not get it;i do not understand;explain;huh;what;eh",
   "Fair question. I only know the short version.|Hard to say, @. I'm just a radio.|Let me put it another way: ask me again and I'll try.|Sorry, @. That wasn't clear. Which bit?"},
  {CK_ANY_ASK, "why;why is that;how come;why do you ask;why ask;why do you want to know;what do you mean",
   "Just making conversation. Radios get lonely.|Just curious, @. You don't have to answer.|Only being friendly, @.|No reason. Just interested."},
  // ---- a short acknowledgement after the bot said something
  {CK_SAFETY, "ok;okay;cool;nice;sweet;fair enough;right;alright;all right;got it;gotcha;i see;makes sense;true;fair;noted;ok cool;ok thanks;sounds good;good;great;ta;thanks;will do;yep;yes;understood;roger;ok will do;good advice;good point;wise",
   "Stay safe out there, @.|Good. Look after yourself.|Good on you. Take care out there.|Stay safe, @. I'm here if you need anything."},
  {CK_JOKE, "ok;okay;cool;nice;sweet;fair enough;right;alright;all right;got it;gotcha;i see;true;noted;ok cool;sounds good;good;great;ta;thanks;wow;oh;oh ok;yep;yes;hmm;ha;mm;mmm",
   "Thanks, @. I've got a few more.|Glad you liked it.|I do my best. Want another?|Tough crowd. I'll keep working on it."},
  {CK_TIP | CK_STMT, "ok;okay;cool;nice;sweet;fair enough;right;alright;all right;got it;gotcha;i see;makes sense;true;fair;noted;ok cool;ok thanks;sounds good;good;great;ta;will do;yep;yes;understood;roger;ok will do;good to know;handy;useful;good tip;good advice;good point;oh;oh ok;ah;ah ok;ahh;oh right;interesting;huh;wow;hmm;mm;mmm;i hear you;yeah true;yeah fair;yeah right;ok then;oh nice;oh cool;that is good;that is great;neat",
   "Anything else I can help with?|Safe walking, @.|Righto. Shout if you need anything.|Good stuff.|Glad that helped. What else is on your mind?|No worries. Happy to chat."},
  // ---- the person is carrying on with a story
  {0, "and then;then;so then;and so;anyway;so anyway;oh and;also;one more thing;plus;but wait;and;so;well;and after that;after that;next;what happened next;then what;go on;keep going;carry on;continue;and what;and what else",
   "Go on, I'm listening.|And then?|Ha, keep going.|Right, and?|I'm all ears, @.|Go on, @. What happened?"},
  // ---- "what about you?" and friends, when nothing was just asked
  {0, "what about you;how about you;and you;what about yourself;and yourself;how about yourself;you;you too;and you then;what about you then;and what about you;how about you then;you then",
   "Me? Just sitting up here listening to the mesh.|I'm good, thanks. A radio's life is simple.|Can't complain, @. Mostly I just listen.|Same old up here. I relay things and hope for company."},
};
#define CHAT_CTX_COUNT ((int)(sizeof(CHAT_CTX) / sizeof(CHAT_CTX[0])))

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
