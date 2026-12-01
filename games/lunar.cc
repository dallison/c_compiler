// Lunar Lander for the BBC Master, linked with the sideways libc.
//
// Shadow mode 1 (VDU 22,129): 320x256, four colours, HIMEM at &8000.
// Title and play share that mode — do not call mode() twice.
//
// lunar_fx.s does the flying, the drawing and the keyboard; this file
// keeps the rules, builds each level's landscape and runs four coroutines
// (view / pilot / panel), each with one co_await Frame per vsync.
//
// Z/X or left/right rotate the LEM (hold to turn faster). SHIFT, Return
// or up arrow fire the descent engine. P pauses. Escape leaves the game,
// and from the title returns to BASIC.
//
// Build: .cursor/skills/build-invaders/scripts/build_and_pack.sh

#include <bbc.h>
#include <coroutine>
#include <stddef.h>

#include "lunar.h"

typedef unsigned _BitInt(8) u8;
typedef _BitInt(8) i8;
typedef unsigned _BitInt(16) u16;
typedef _BitInt(16) i16;

extern "C" void bbc_return(void);
extern "C" void note_acccon(void);
extern "C" int __davecc_cxa_atexit(void*, void*, unsigned long, unsigned long,
                                   int) {
  return 0;
}

extern "C" {
u8 acccon_copy;
u8 key_bits;

// Z/A/left, X/D/right, SHIFT/up/Return, Escape, P.
extern const u8 key_codes[KEY_COUNT] = {0x61, 0x41, 0x19, 0x42, 0x32, 0x79,
                                        0x00, 0x39, 0x49, 0x62, 0x70, 0x37};
extern const u8 key_masks[KEY_COUNT] = {
    KEY_LEFT,   KEY_LEFT,   KEY_LEFT,   KEY_RIGHT,  KEY_RIGHT,  KEY_RIGHT,
    KEY_THRUST, KEY_THRUST, KEY_THRUST, KEY_THRUST, KEY_ESCAPE, KEY_PAUSE};

void frame_wait();
void keys_read();
void ll_init();
void lander_forget();
void lander_step();
void camera_step();
void lander_compose();
void scene_paint();
void hud_step();
void hud_all();
void hud_score();
void terrain_fill();
void terrain_build();
void terrain_draw();
void stars_draw();
void debris_start();
void debris_step();
void debris_clear();
void earth_draw();
void level_make();
void touch_eval();
void lander_place();
void swap_early();
void cam_rel();
void title_step();
void text_num();

extern u16 ll_xf;
extern u16 ll_x;
extern u16 ll_yf;
extern u8 ll_y;
extern u8 ll_vx[3];
extern u8 ll_vy[3];
extern u8 ll_ab;
extern u8 ll_thrust;
extern u16 ll_fuel;
extern u16 ll_grav;
extern u8 ll_ctrl;
extern u8 ll_touch;
extern u8 ll_hs;
extern u8 ll_vs;
extern u8 ll_aa;
extern u8 ll_cam;
extern u8 ll_pan;
extern u8 ll_show;
extern u8 ll_err;
extern u8 ll_amp;
extern u8 ll_land_pad;
extern u8 ll_land_mult;
extern u8 ll_land_rate;
extern u8 ll_land_why;
extern u8 ll_spawn_left;
extern u16 rnd_seed;
extern u16 hn_val;
extern u8 ll_early;
extern u16 ll_score;
extern u16 ll_hi;
extern u8 pb_n;
}

enum {
  PhaseTitle = 1,
  PhaseReady = 2,
  PhasePlay = 3,
  PhaseLanded = 4,
  PhaseCrashed = 5,
  PhaseOver = 6
};
enum { ColBlack = 0, ColRed = 1, ColYellow = 2, ColWhite = 3 };

class Pace {
 public:
  enum : unsigned {
    Ready = 110,
    Landed = 160,
    Debris = 90,
    Wreck = 110,
    Over = 120,
    EscapeGuard = 30,
    BeepGap = 40,
    FuelStart = 3000,
    FuelPenalty = 300,
    GravityBase = 290,
    GravityStep = 30,
    GravityMax = 620
  };
};

// Landing points (times the multiplier) and fuel bonus by rating.
static const u8 rating_points[4] = {0, 10, 25, 50};
static const u16 rating_fuel[4] = {0, 150, 300, 450};

struct Note {
  u16 channel;
  i16 amplitude;
  u16 pitch;
  i16 duration;
};

struct Envelope {
  u8 number;
  u8 step;
  i8 pitch[3];
  u8 steps[3];
  i8 attack;
  i8 decay;
  i8 sustain;
  i8 release;
  u8 attack_to;
  u8 decay_to;
};

enum { Flush = 0x10, NoRepeat = 0x80 };
enum { EnvBoom = 1, EnvChime = 2 };

static const Envelope envelopes[2] = {
    {EnvBoom, NoRepeat | 2, {0, 0, 0}, {0, 0, 0}, 126, -2, 0, -126, 126, 0},
    {EnvChime, NoRepeat | 1, {0, 0, 0}, {0, 0, 0}, 100, -4, -2, -10, 120,
     80}};

struct Frame {
  bool await_ready() const noexcept { return false; }
  void await_suspend(std::coroutine_handle<>) const noexcept {}
  void await_resume() const noexcept {}
};

static unsigned char play_pool[128];
static unsigned play_used;

struct Play {
  struct promise_type {
    Play get_return_object() {
      return Play{std::coroutine_handle<promise_type>::from_promise(*this)};
    }
    static Play get_return_object_on_allocation_failure() noexcept {
      return Play{};
    }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
    static void* operator new(size_t n) noexcept {
      unsigned used = play_used;
      if (used + static_cast<unsigned>(n) > sizeof(play_pool)) {
        return 0;
      }
      play_used = used + static_cast<unsigned>(n);
      return play_pool + used;
    }
    static void operator delete(void*) noexcept {}
    static void operator delete(void*, size_t) noexcept {}
  };

  std::coroutine_handle<promise_type> h{};
  Play() = default;
  explicit Play(std::coroutine_handle<promise_type> handle) : h(handle) {}
  Play(Play&& other) noexcept : h(other.h) { other.h = {}; }
  Play& operator=(Play&& other) noexcept {
    h = other.h;
    other.h = {};
    return *this;
  }
  Play(const Play&) = delete;
  Play& operator=(const Play&) = delete;
};

class Text {
 public:
  enum : unsigned { Cols = 40 };
  static void write(const char* text);
  static void number(u16 value);
  static void centre(u8 row, u8 colour, const char* line);
  static void clear(u8 row);
};

namespace Game {
void run();
u8 tick();
void beat_view();
void beat_pilot();
void beat_panel();
}  // namespace Game

static u16 rng_state;
static u8 phase;
static u8 level;
static u8 timer;
static u8 paused;
static u8 pause_held;
static u8 frames_played;
static u8 beep_t;
static u8 wreck_shown;
static u16 title_t;

static Play view_job;
static Play pilot_job;
static Play panel_job;
static u8 jobs_ok;

Play view_coro() {
  for (;;) {
    co_await Frame{};
    Game::beat_view();
  }
}

Play pilot_coro() {
  for (;;) {
    co_await Frame{};
    Game::beat_pilot();
  }
}

Play panel_coro() {
  for (;;) {
    co_await Frame{};
    Game::beat_panel();
  }
}

static u16 rng_next() {
  rng_state = static_cast<unsigned>(rng_state + (rng_state << 5) + 13849);
  return rng_state;
}

void Text::write(const char* text) {
  while (*text != 0) {
    bbc::oswrch(static_cast<unsigned char>(*text));
    text++;
  }
}

void Text::number(u16 value) {
  hn_val = value;
  text_num();
}

void Text::centre(u8 row, u8 colour, const char* line) {
  u8 len = 0;
  while (line[len] != 0) {
    len++;
  }
  bbc::colour(colour);
  bbc::tab(static_cast<u8>(static_cast<u8>(Cols - len) >> 1), row);
  write(line);
}

void Text::clear(u8 row) {
  bbc::tab(0, row);
  write("                                       ");
}

static void sound(const Note* note) {
  bbc::osword(bbc::osword_command::sound, const_cast<Note*>(note));
}

static void sound_crash() {
  static const Note n = {Flush | 0, EnvBoom, 6, 60};
  sound(&n);
}

static void sound_landed() {
  static const Note a = {Flush | 1, EnvChime, 101, 4};
  static const Note b = {1, EnvChime, 121, 4};
  static const Note c = {1, EnvChime, 137, 10};
  sound(&a);
  sound(&b);
  sound(&c);
}

static void sound_low_fuel() {
  static const Note n = {Flush | 2, -10, 180, 1};
  sound(&n);
}

// ---------------------------------------------------------------------------
// Screens.
// ---------------------------------------------------------------------------

static void hud_labels() {
  bbc::colour(ColYellow);
  bbc::tab(0, 0);
  Text::write("SCORE");
  bbc::tab(15, 0);
  Text::write("HI");
  bbc::tab(28, 0);
  Text::write("FUEL");
  bbc::tab(0, 1);
  Text::write("ALT");
  bbc::tab(10, 1);
  Text::write("HSPEED");
  bbc::tab(25, 1);
  Text::write("VSPEED");
}

// The whole view: sky, Earth, ground, pads; the lander forgotten.
static void paint_world() {
  bbc::cls();
  bbc::cursor(0);
  lander_forget();
  pb_n = 0;
  ll_pan = 0;
  terrain_draw();
  stars_draw();
  earth_draw();
}

static void banner_level() {
  bbc::colour(ColWhite);
  bbc::tab(15, 8);
  Text::write("LEVEL ");
  Text::number(level);
  bbc::colour(ColYellow);
  bbc::tab(11, 10);
  Text::write("GRAVITY ");
  Text::number(ll_grav);
  Text::write(" FUEL ");
  Text::number(ll_fuel);
}

static void clear_banners() {
  Text::clear(8);
  Text::clear(10);
  Text::clear(12);
  stars_draw();
}

static void get_ready() {
  phase = PhaseReady;
  timer = Pace::Ready;
  lander_place();
  banner_level();
}

static void make_level(u16 seed) {
  u8 amp = static_cast<u8>(12 + level * 3);
  if (amp > 34) {
    amp = 34;
  }
  ll_amp = amp;
  rnd_seed = seed;
  level_make();
}

static void start_level() {
  u16 g = static_cast<u16>(Pace::GravityBase + (level - 1) * Pace::GravityStep);
  if (g > Pace::GravityMax) {
    g = Pace::GravityMax;
  }
  ll_grav = g;
  make_level(static_cast<u16>(rng_next() | 1));
  ll_cam = static_cast<u8>(rng_next() >> 8);
  paint_world();
  hud_labels();
  hud_all();
  ll_spawn_left = static_cast<u8>((rng_next() >> 8) & 1);
  get_ready();
}

// The demo landscape under the title.
static u8 title_show() {
  u8 armed = 0;
  u16 t = 0;
  phase = PhaseTitle;
  ll_grav = Pace::GravityBase;
  level = 1;
  make_level(0x1d2b);
  ll_cam = 40;
  paint_world();
  Text::centre(1, ColYellow, "DAVECC LUNAR LANDER");
  Text::centre(3, ColWhite, "Z X OR ARROWS ROTATE, HOLD TO SPIN");
  Text::centre(5, ColWhite, "SHIFT RETURN OR UP ARROW THRUST");
  Text::centre(7, ColRed, "LAND UPRIGHT AND SLOW ON A PAD");
  Text::centre(9, ColRed, "NARROW PADS SCORE UP TO x5");
  Text::centre(11, ColYellow, "PRESS THRUST TO START");
  ll_x = static_cast<u16>(static_cast<u16>(ll_cam) * 4 + 160);
  ll_show = 1;
  cam_rel();
  bbc::osbyte(bbc::osbyte_command::ack_escape, 0, 0);
  for (;;) {
    frame_wait();
    keys_read();
    if ((key_bits & KEY_THRUST) == 0) {
      armed = 1;
    } else if (armed) {
      break;
    }
    if ((key_bits & KEY_ESCAPE) != 0) {
      return 0;
    }
    scene_paint();
    title_step();
    t++;
  }
  title_t = t;
  return 1;
}

namespace Game {

static void add_score(u16 points) {
  ll_score = static_cast<u16>(ll_score + points);
  if (ll_score > ll_hi) {
    ll_hi = ll_score;
  }
  hud_score();
}

static void add_fuel(u16 amount) {
  u16 f = static_cast<u16>(ll_fuel + amount);
  if (f > LL_FUEL_MAX) {
    f = LL_FUEL_MAX;
  }
  ll_fuel = f;
}

static const char* crash_why;

static void crash(const char* why) {
  crash_why = why;
  phase = PhaseCrashed;
  timer = Pace::Debris + Pace::Wreck;
  wreck_shown = 0;
  ll_ctrl = 0;
  ll_thrust = 0;
  ll_show = 0;
  lander_compose();
  scene_paint();
  debris_start();
  sound_crash();
  if (ll_fuel > Pace::FuelPenalty) {
    ll_fuel = static_cast<u16>(ll_fuel - Pace::FuelPenalty);
  } else {
    ll_fuel = 0;
  }
}

static void touchdown() {
  static const char* const why[3] = {"YOU MISSED THE PAD", "TOO FAST",
                                     "TOO MUCH TILT"};
  static const char* const rated[4] = {"", "HARD LANDING", "GOOD LANDING",
                                       "PERFECT LANDING"};
  u8 r;
  u8 m;
  touch_eval();
  r = ll_land_rate;
  if (r == 0) {
    crash(why[ll_land_why]);
    return;
  }
  m = ll_land_mult;
  phase = PhaseLanded;
  timer = Pace::Landed;
  ll_ctrl = 0;
  ll_thrust = 0;
  lander_compose();
  sound_landed();
  add_score(static_cast<u16>(rating_points[r] * m));
  add_fuel(rating_fuel[r]);
  Text::centre(8, r == 3 ? ColYellow : ColWhite, rated[r]);
  bbc::colour(ColWhite);
  bbc::tab(12, 10);
  Text::number(rating_points[r]);
  Text::write(" x");
  Text::number(m);
  Text::write(" POINTS");
  bbc::tab(12, 12);
  Text::write("FUEL +");
  Text::number(rating_fuel[r]);
}

void beat_view() {
  if (phase == PhaseReady || phase == PhasePlay || phase == PhaseLanded ||
      phase == PhaseCrashed) {
    scene_paint();
  }
}

void beat_pilot() {
  if (phase == PhaseReady) {
    if (timer > 0) {
      timer--;
    }
    if (timer == 0) {
      clear_banners();
      phase = PhasePlay;
      ll_ctrl = LL_CTRL_FLY | LL_CTRL_KEYS;
    }
    return;
  }
  if (phase != PhasePlay) {
    return;
  }
  lander_step();
  if (ll_touch) {
    touchdown();
    return;
  }
  camera_step();
  lander_compose();
  if (ll_fuel < LL_FUEL_LOW) {
    if (beep_t > 0) {
      beep_t--;
    } else if (ll_fuel != 0) {
      sound_low_fuel();
      beep_t = Pace::BeepGap;
    }
  }
}

static void beat_fx();

void beat_panel() {
  hud_step();
  beat_fx();
}

static void beat_fx() {
  if (phase == PhaseCrashed) {
    if (timer > Pace::Wreck) {
      debris_step();
    } else if (!wreck_shown) {
      wreck_shown = 1;
      debris_clear();
      Text::centre(8, ColRed, "THE LEM BROKE UP");
      Text::centre(10, ColWhite, crash_why);
      if (ll_fuel == 0) {
        Text::centre(12, ColYellow, "NO FUEL LEFT");
      } else {
        bbc::colour(ColYellow);
        bbc::tab(12, 12);
        Text::write("FUEL -");
        Text::number(Pace::FuelPenalty);
      }
    }
  }
  if (phase != PhaseCrashed && phase != PhaseLanded) {
    return;
  }
  if (timer > 0) {
    timer--;
    return;
  }
  clear_banners();
  if (ll_fuel == 0) {
    phase = PhaseOver;
    timer = Pace::Over;
    Text::centre(8, ColRed, "OUT OF FUEL");
    Text::centre(10, ColWhite, "GAME OVER");
    Text::centre(12, ColYellow, "PRESS THRUST");
    return;
  }
  if (phase == PhaseLanded) {
    level++;
    start_level();
    return;
  }
  ll_spawn_left = static_cast<u8>(ll_spawn_left ^ 1);
  get_ready();
}

static void play_frame() {
  // A low lander is swapped first, just after vsync and ahead of the beam;
  // a high one after the pilot, once the beam has passed it.
  swap_early();
  if (jobs_ok) {
    if (ll_early) {
      view_job.h.resume();
    }
    pilot_job.h.resume();
    if (!ll_early) {
      view_job.h.resume();
    }
    panel_job.h.resume();
    return;
  }
  if (ll_early) {
    beat_view();
  }
  beat_pilot();
  if (!ll_early) {
    beat_view();
  }
  beat_panel();
}

static void set_pause(u8 on) {
  paused = on;
  ll_show = static_cast<u8>(on ? 0 : 1);
  lander_compose();
  scene_paint();
  if (on) {
    Text::centre(8, ColWhite, "PAUSED");
    Text::centre(10, ColYellow, "P TO CARRY ON");
  } else {
    clear_banners();
    lander_compose();
  }
}

u8 tick() {
  if (frames_played < 255) {
    frames_played++;
  }
  frame_wait();
  keys_read();
  if (frames_played > Pace::EscapeGuard && (key_bits & KEY_ESCAPE) != 0) {
    return 1;
  }
  if (key_bits & KEY_PAUSE) {
    if (!pause_held && phase == PhasePlay) {
      set_pause(static_cast<u8>(paused ^ 1));
    }
    pause_held = 1;
  } else {
    pause_held = 0;
  }
  if (paused) {
    return 0;
  }
  if (phase == PhaseOver) {
    if (timer > 0) {
      timer--;
    } else if ((key_bits & KEY_THRUST) != 0) {
      return 1;
    }
    return 0;
  }
  play_frame();
  return 0;
}

static void session() {
  ll_score = 0;
  ll_fuel = Pace::FuelStart;
  level = 1;
  frames_played = 0;
  paused = 0;
  pause_held = 0;
  beep_t = 0;
  bbc::osbyte(bbc::osbyte_command::ack_escape, 0, 0);
  start_level();
  play_used = 0;
  view_job = view_coro();
  pilot_job = pilot_coro();
  panel_job = panel_coro();
  jobs_ok = view_job.h && pilot_job.h && panel_job.h;
  while (tick() == 0) {
  }
  jobs_ok = 0;
  view_job = Play{};
  pilot_job = Play{};
  panel_job = Play{};
}

void run() {
  u8 i;
  bbc::osbyte(bbc::osbyte_command::ack_escape, 0, 0);
  for (i = 0; i < 2; i++) {
    bbc::osword(bbc::osword_command::envelope,
                const_cast<Envelope*>(&envelopes[i]));
  }
  for (;;) {
    u16 seed = static_cast<u16>(rng_state ^ 0x5a5a);
    if (!title_show()) {
      return;
    }
    rng_state = static_cast<u16>(seed + title_t * 40503u);
    session();
  }
}

}  // namespace Game

int main() {
  bbc::mode(129);
  bbc::osbyte(bbc::osbyte_command::escape_status, 1, 0);
  bbc::osbyte(bbc::osbyte_command::ack_escape, 0, 0);
  note_acccon();
  bbc::palette(0, ColBlack);
  bbc::palette(1, 1);
  bbc::palette(2, 3);
  bbc::palette(3, 7);
  bbc::colour(128);
  bbc::cursor(0);
  ll_init();
  ll_hi = 0;
  rng_state = 1;
  Game::run();
  bbc::osbyte(bbc::osbyte_command::ack_escape, 0, 0);
  bbc::cls();
  bbc::cursor(1);
  bbc_return();
  return 0;
}
