#include "SeedContent.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "MessageStores.h"
#include "Storage.h"

namespace {

// ------------------------------------------------------------------ books
// Retellings of Aesop's fables (public domain), written fresh for PocketlumeOS.
const char kFables[] = R"TXT(Fables Retold
Retold from Aesop for PocketlumeOS

1. The Tortoise and the Hare

On the edge of a meadow lived a hare who was very proud of his legs. Every morning he ran a loop around the pond before the dew had dried, and every evening he told anyone who would listen how fast he had been.

One afternoon a tortoise was crossing the path on her way to the clover patch. The hare laughed. "At that speed you will reach the clover next spring," he said.

The tortoise looked up. "Then race me," she said. "From the old oak to the far gate."

The animals of the meadow gathered at once, because nothing draws a crowd like a promise of embarrassment. The fox agreed to start the race, and the crow flew ahead to watch the gate.

At the word the hare was gone, a brown streak through the grass. In a few heartbeats he was halfway to the gate. He looked back and could barely see the tortoise, a small dark stone in the distance, still moving.

"There is no hurry," the hare told himself. The sun was warm and the bank was soft. He lay down to wait for her, and to make the waiting more pleasant he closed his eyes.

The tortoise did not stop. She did not run, because she could not, and she did not rest, because she had decided not to. Step, and step, and step. She passed the sleeping hare without a word.

When the hare woke, the shadows had grown long. He leapt up and raced for the gate faster than he had ever run, but the crow was already cawing, and the tortoise was already there, breathing slowly, looking at the clover on the other side.

Moral: Steady effort beats careless talent.

2. The Fox and the Grapes

A fox came into a vineyard at the end of a dry summer. The vines hung high on a trellis, and the grapes were dark and heavy and smelled of sugar.

He jumped and missed. He took a run and jumped again and missed by more. He tried from a stone, from a barrel, from the other side of the row. Each time the grapes swung just past his teeth.

At last he sat down, licked his paw, and looked up with an air of great wisdom.

"Sour," he said to no one in particular. "Anyone can see they are not ripe. I would not eat them if they fell into my mouth."

And he trotted off with his nose in the air, very pleased with himself, and very hungry.

Moral: It is easy to scorn what we cannot have.

3. The Ant and the Grasshopper

All summer long the grasshopper sang in the tall grass. All summer long the ant walked past him carrying seeds, one at a time, down into her nest.

"Stop and listen," the grasshopper called. "Nobody works in weather like this."

"Winter is coming," said the ant, and kept walking.

The grasshopper laughed and played another song. There was food everywhere; it seemed there always would be.

Then the first frost came. The grass turned brown and stiff, and the seeds were gone under the snow. The grasshopper, thin and cold, knocked at the door of the ant's nest and asked for something to eat.

The ant looked at him for a long moment. "What did you do all summer?" she asked.

"I sang," said the grasshopper.

"Then come in and sing for us," said the ant, "and next summer, carry seeds with me in the mornings. You can sing in the afternoons."

Moral: Prepare today for the needs of tomorrow, and share when you can.

4. The Lion and the Mouse

A lion was asleep in the shade when a mouse, running for her life from an owl, ran straight across his nose. The lion woke and pinned her under one huge paw.

"Please," squeaked the mouse. "Let me go, and one day I will repay you."

The lion was so amused at the idea of a mouse helping a lion that he lifted his paw and let her run.

Weeks later the lion walked into a hunter's net. The ropes tightened as he struggled, and his roar shook the trees. The mouse heard it and came running. She found the knot that held the net and began to gnaw. It took a long time. Her teeth ached. But one rope parted, then another, and the lion pulled himself free.

"You laughed at me," said the mouse. "Now you know that even a mouse can help a lion."

Moral: No act of kindness is ever wasted, and no friend is too small.

5. The Shepherd Boy and the Wolf

A boy was set to watch the sheep on a hill above the village. The days were long and nothing happened in them, so one morning he ran down the hill shouting, "Wolf! Wolf!"

The villagers dropped their work and ran up with sticks and pitchforks. There was no wolf, only the boy, laughing. They went back down, grumbling.

A week later he did it again, and again they came, and again there was no wolf.

Then one evening a real wolf slipped out of the trees. The boy ran down the hill shouting "Wolf! Wolf!" as loudly as he could. The villagers looked up from their suppers, shook their heads, and stayed where they were.

Moral: A liar is not believed even when he tells the truth.
)TXT";

// Original story, written for PocketlumeOS.
const char kLighthouse[] = R"TXT(The Lighthouse Radio
An original story for PocketlumeOS

The lighthouse on Kestrel Point had not been kept by a person for eleven years. A machine turned the lamp, a machine logged the weather, and once a month a boat came out with fuel and a technician who never stayed past the afternoon tide.

Mira was the technician's niece. She was twelve, and she had been allowed to come along on the condition that she touch nothing.

She touched the radio.

It sat on a shelf in the keeper's old room, under a sheet that had turned the colour of weak tea. It had brass knobs and a dial with names on it instead of numbers: Harbour, Fleet, Weather, Far. When she turned it on, the valves warmed with a smell like toast, and the speaker hissed.

"That thing has not worked since before you were born," her uncle said from the stairs. "Leave it, we have the generator to check."

She left it on.

The hiss became a hum, and the hum became a voice, very faint, as if it were coming through a long pipe. "Kestrel Point, Kestrel Point," it said. "Is anyone keeping the light?"

Mira looked at the stairs. Her uncle was already gone, his boots ringing on the iron steps. She picked up the microphone, which was heavier than it looked, and pressed the button on the side.

"This is Kestrel Point," she said. "The light is on. A machine keeps it."

There was a long pause. "A machine," said the voice. "Well. That will have to do. This is the Marigold, fishing out of Haven. We have lost our instruments and the fog has come down. We can see nothing. Can your machine tell us where the rocks are?"

Mira looked around the room. There was the logbook, filled in by a printer. There was a chart on the wall, yellow and curling, with the rocks marked in red ink and the depths in tiny numbers. And there was the window, and outside the window the fog, white and blind, with the lamp above it sweeping a slow, useless circle.

"The machine cannot tell you anything," she said. "But I can read the chart. Can you hear the horn?"

The fog horn was another machine. Every thirty seconds it gave a low groan that she felt in her teeth.

"We hear it," said the Marigold. "Faint. To our left, we think."

"Then you are north of the point," Mira said, finding the word NORTH on the chart and the little drawing of the lighthouse beneath it. "The rocks are south and west of me. If you keep the horn on your left and go slowly, you will come into the deep channel. It says thirty fathoms there."

"Thirty fathoms," repeated the voice. "Slowly. All right."

For an hour she talked to them. She counted the seconds between the horn and the moment they heard it, and worked out, with a pencil on the back of the logbook, how far away they were. She told them when the bell buoy should come up on their right, and it did. She told them when to turn into the harbour mouth, and they did. When they finally said, "We see the harbour lights," she found that her hand had gone numb around the microphone.

Her uncle came back up the stairs as she was switching the radio off.

"I told you to leave that alone," he said.

"I know," said Mira. "It works, though."

He looked at the chart, at the pencil marks on the logbook, at her face. He did not say anything else about it. But the next month, when the boat went out to Kestrel Point, the technician brought two flasks of tea instead of one, and a new sheet for the radio that he did not use, and he did not mind at all when the afternoon tide came and went and they were still there, listening.

THE END
)TXT";

const char kTinyGuide[] = R"TXT(Pocket Guide to PocketlumeOS
Written for PocketlumeOS

Welcome. This little book explains the gestures and shortcuts of your device.

The home bar
At the bottom of the screen is a thin bar. Tap it to go home. Swipe up from it to go home as well. Press and hold it to open Recents, where your last apps wait as cards. Swipe a card up to close it.

Going back
Swipe right from the left edge of the screen to go back one step. Inside an app this closes the top page; at the first page of an app it returns to the app you came from.

The BOOT key
The small BOOT key on the side works as a hardware button. A short press goes home. A long press locks the device.

Control Center
Swipe down from the status bar to open Control Center: brightness, volume, Wi-Fi, flashlight, do not disturb, theme and your notifications.

Reading
In Books, tap the right side of a page to turn forward and the left side to go back. Tap the middle to show the menu with the font size and the page slider. Your place is remembered.

Honesty about hardware
This board has no camera, no cellular modem and no compass sensor. Apps that would normally use them tell you so. Phone and Messages talk to other PocketlumeOS devices nearby over the air. Compass works if you connect a QMC5883L or HMC5883L module, and otherwise shows the direction of the sun from the clock and your city.

Enjoy your device.
)TXT";

struct BookDef {
  const char *file;
  const char *text;
};
const BookDef kBooks[] = {
    {"Fables Retold.txt", kFables},
    {"The Lighthouse Radio.txt", kLighthouse},
    {"Pocket Guide.txt", kTinyGuide},
};

// ------------------------------------------------------------------ notes
const char *const kNotes[][2] = {
    {"welcome.txt", "Welcome to Notes\nNotes are saved automatically as you type.\n\nTap the pin to keep a note at the top. "
                    "Use Share to send a note to Messages or Mail, and the search field to find words in all notes."},
    {"ideas.txt", "Weekend ideas\n- Walk to the old harbour\n- Try the bread recipe again, less salt\n- Repot the basil\n"
                  "- Call grandma on Sunday"},
    {"gestures.txt", "Gesture cheat sheet\nTap home bar: home\nHold home bar: recents\nSwipe from left edge: back\n"
                     "Swipe down on status bar: Control Center\nBOOT short: home, BOOT long: lock"},
};

const char kBookmarks[] = R"JSON({"v":1,"items":[
{"t":"Example page","u":"https://example.com/","f":"Start"},
{"t":"Encyclopedia (mobile)","u":"https://en.m.wikipedia.org/wiki/Special:Random","f":"Reading"},
{"t":"Public-domain books","u":"https://www.gutenberg.org/","f":"Reading"},
{"t":"Text-only news","u":"https://text.npr.org/","f":"News"},
{"t":"Plain-text weather API docs","u":"https://open-meteo.com/en/docs","f":"Tools"}
]})JSON";

// ------------------------------------------------------------------ WAV
// "Welcome Chime": an original 4-second arpeggio, 11025 Hz, 8-bit mono.
void writeChimeWav(const char *path) {
  const uint32_t rate = 11025;
  const uint8_t notes[] = {72, 76, 79, 84, 79, 76, 77, 81, 84, 89, 84, 81, 79, 83, 86, 91};
  const uint32_t noteLen = rate / 4; // 16 notes x 250 ms
  const uint32_t n = noteLen * (uint32_t)sizeof(notes);
  uint8_t *buf = static_cast<uint8_t *>(heap_caps_malloc(44 + n, MALLOC_CAP_SPIRAM));
  if (!buf) return;
  auto u32 = [&](int o, uint32_t v) {
    buf[o] = (uint8_t)v;
    buf[o + 1] = (uint8_t)(v >> 8);
    buf[o + 2] = (uint8_t)(v >> 16);
    buf[o + 3] = (uint8_t)(v >> 24);
  };
  memcpy(buf, "RIFF", 4);
  u32(4, 36 + n);
  memcpy(buf + 8, "WAVEfmt ", 8);
  u32(16, 16);
  buf[20] = 1;
  buf[21] = 0;
  buf[22] = 1;
  buf[23] = 0;
  u32(24, rate);
  u32(28, rate);
  buf[32] = 1;
  buf[33] = 0;
  buf[34] = 8;
  buf[35] = 0;
  memcpy(buf + 36, "data", 4);
  u32(40, n);
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t ni = i / noteLen, t = i % noteLen;
    double f = 440.0 * pow(2.0, (notes[ni] - 69) / 12.0);
    double env = exp(-3.5 * (double)t / noteLen);
    double s = sin(2.0 * M_PI * f * i / rate) * 0.7 + sin(4.0 * M_PI * f * i / rate) * 0.2;
    buf[44 + i] = (uint8_t)(128 + (int)(s * env * 100.0));
  }
  Storage::writeAtomic(path, buf, 44 + n);
  heap_caps_free(buf);
}

// ------------------------------------------------------------------ BMP pictures (24-bit, bottom-up)
using PixelFn = void (*)(int x, int y, int w, int h, uint8_t &r, uint8_t &g, uint8_t &b);

void writeBmp(const char *path, int w, int h, PixelFn fn) {
  int row = (w * 3 + 3) & ~3;
  uint32_t size = 54 + (uint32_t)row * (uint32_t)h;
  uint8_t *buf = static_cast<uint8_t *>(heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM));
  if (!buf) return;
  auto u32 = [&](int o, uint32_t v) {
    buf[o] = (uint8_t)v;
    buf[o + 1] = (uint8_t)(v >> 8);
    buf[o + 2] = (uint8_t)(v >> 16);
    buf[o + 3] = (uint8_t)(v >> 24);
  };
  buf[0] = 'B';
  buf[1] = 'M';
  u32(2, size);
  u32(10, 54);
  u32(14, 40);
  u32(18, (uint32_t)w);
  u32(22, (uint32_t)h);
  buf[26] = 1;
  buf[28] = 24;
  u32(34, (uint32_t)row * (uint32_t)h);
  u32(38, 2835);
  u32(42, 2835);
  for (int y = 0; y < h; ++y) {
    uint8_t *p = buf + 54 + (size_t)(h - 1 - y) * (size_t)row;
    for (int x = 0; x < w; ++x) {
      uint8_t r, g, b;
      fn(x, y, w, h, r, g, b);
      p[x * 3] = b;
      p[x * 3 + 1] = g;
      p[x * 3 + 2] = r;
    }
  }
  Storage::writeAtomic(path, buf, size);
  heap_caps_free(buf);
}

uint8_t clamp8(float v) { return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v)); }

void auroraPx(int x, int y, int w, int h, uint8_t &r, uint8_t &g, uint8_t &b) {
  float fx = (float)x / w, fy = (float)y / h;
  float band = sinf(fx * 6.0f + sinf(fx * 3.0f) * 1.5f) * 0.12f + 0.35f;
  float glow = expf(-powf((fy - band) * 7.0f, 2.0f));
  float star = ((x * 7919 + y * 104729) % 997) == 0 ? 200.0f : 0.0f;
  r = clamp8(10 + 40 * glow * fx + star);
  g = clamp8(14 + 220 * glow + star);
  b = clamp8(40 + 90 * (1 - fy) + 120 * glow * (1 - fx) + star);
}

void dunesPx(int x, int y, int w, int h, uint8_t &r, uint8_t &g, uint8_t &b) {
  float fx = (float)x / w, fy = (float)y / h;
  float ridge1 = 0.55f + 0.08f * sinf(fx * 5.0f + 0.7f);
  float ridge2 = 0.72f + 0.06f * sinf(fx * 8.0f + 2.1f);
  if (fy < ridge1) { // sky gradient with sun
    float sun = expf(-(powf((fx - 0.7f) * 6.0f, 2.0f) + powf((fy - 0.3f) * 6.0f, 2.0f)));
    r = clamp8(250 - 60 * fy + 5 * sun);
    g = clamp8(170 - 80 * fy + 80 * sun);
    b = clamp8(110 + 60 * fy + 40 * sun);
  } else if (fy < ridge2) {
    float shade = 0.6f + 0.4f * sinf(fx * 5.0f + 0.7f);
    r = clamp8(200 * shade + 30);
    g = clamp8(120 * shade + 20);
    b = clamp8(60 * shade + 10);
  } else {
    float shade = 0.5f + 0.5f * sinf(fx * 8.0f + 2.1f + fy * 3.0f);
    r = clamp8(150 * shade + 60);
    g = clamp8(80 * shade + 35);
    b = clamp8(40 * shade + 20);
  }
}

void tilesPx(int x, int y, int w, int h, uint8_t &r, uint8_t &g, uint8_t &b) {
  (void)w;
  (void)h;
  int cx = x / 20, cy = y / 20;
  int lx = x % 20, ly = y % 20;
  bool border = lx == 0 || ly == 0;
  int hue = (cx * 37 + cy * 61) % 360;
  float hf = hue / 60.0f;
  int i = (int)hf;
  float f = hf - i;
  float v = border ? 0.15f : 0.85f - ((lx + ly) % 20) * 0.01f;
  float s = 0.55f;
  float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
  float rr, gg, bb;
  switch (i % 6) {
  case 0: rr = v; gg = t; bb = p; break;
  case 1: rr = q; gg = v; bb = p; break;
  case 2: rr = p; gg = v; bb = t; break;
  case 3: rr = p; gg = q; bb = v; break;
  case 4: rr = t; gg = p; bb = v; break;
  default: rr = v; gg = p; bb = q; break;
  }
  r = clamp8(rr * 255);
  g = clamp8(gg * 255);
  b = clamp8(bb * 255);
}

void writeIfMissing(const char *path, const char *text) {
  if (!Storage::exists(path)) Storage::writeTextAtomic(path, text);
}

void seedContacts() {
  if (Storage::exists(FS_ROOT "/contacts.json")) return;
  ContactsStore::begin();
  struct Sample {
    const char *name, *phone, *email, *note;
    bool fav;
  };
  const Sample samples[] = {
      {"Ada Lane", "+355 69 555 0101", "ada@example.com", "Sample contact", true},
      {"Ben Ortiz", "+355 69 555 0102", "ben@example.com", "Sample contact", false},
      {"Chen Wu", "+355 69 555 0103", "chen@example.com", "Sample contact", false},
      {"Dana Petrov", "+355 69 555 0104", "dana@example.com", "Sample contact", true},
  };
  for (const Sample &s : samples) {
    Contact c = {};
    strlcpy(c.name, s.name, sizeof(c.name));
    strlcpy(c.phone, s.phone, sizeof(c.phone));
    strlcpy(c.email, s.email, sizeof(c.email));
    strlcpy(c.note, s.note, sizeof(c.note));
    c.fav = s.fav;
    ContactsStore::add(c);
  }
}
} // namespace

namespace SeedContent {

void writeAll() {
  char path[96];
  for (const BookDef &b : kBooks) {
    snprintf(path, sizeof(path), FS_ROOT "/books/%s", b.file);
    writeIfMissing(path, b.text);
  }
  for (const auto &n : kNotes) {
    snprintf(path, sizeof(path), FS_ROOT "/notes/%s", n[0]);
    writeIfMissing(path, n[1]);
  }
  writeIfMissing(FS_ROOT "/bookmarks.json", kBookmarks);
  if (!Storage::exists(FS_ROOT "/music/Welcome Chime.wav")) writeChimeWav(FS_ROOT "/music/Welcome Chime.wav");
  if (!Storage::exists(FS_ROOT "/photos/Aurora.bmp")) writeBmp(FS_ROOT "/photos/Aurora.bmp", 240, 160, auroraPx);
  if (!Storage::exists(FS_ROOT "/photos/Dunes.bmp")) writeBmp(FS_ROOT "/photos/Dunes.bmp", 240, 160, dunesPx);
  if (!Storage::exists(FS_ROOT "/photos/Tiles.bmp")) writeBmp(FS_ROOT "/photos/Tiles.bmp", 160, 160, tilesPx);
  seedContacts();
}

int bookCount() { return (int)(sizeof(kBooks) / sizeof(kBooks[0])); }
const char *bookFile(int idx) { return kBooks[idx % bookCount()].file; }

} // namespace SeedContent
