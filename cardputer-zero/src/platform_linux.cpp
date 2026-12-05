// Materiel de la CardputerZero sous Linux : ecran (framebuffer), clavier (evdev),
// batterie, radios (rfkill), horloge (RTC), cles USB, clavier USB (gadget HID).
#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <linux/rfkill.h>
#include <linux/rtc.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

namespace plat {

// ---------------------------------------------------------------- Arret
static volatile sig_atomic_t stopFlag = 0;
static void onSignal(int) { stopFlag = 1; }
bool stopRequested() { return stopFlag != 0; }

static bool fileExists(const char* p) {
  struct stat st;
  return stat(p, &st) == 0;
}

static bool readLine(const char* path, char* out, size_t n) {
  FILE* f = fopen(path, "r");
  if (!f) return false;
  bool ok = fgets(out, (int)n, f) != nullptr;
  fclose(f);
  if (ok) out[strcspn(out, "\r\n")] = 0;
  return ok;
}

static bool writeText(const char* path, const char* s) {
  int fd = open(path, O_WRONLY);
  if (fd < 0) return false;
  bool ok = write(fd, s, strlen(s)) == (ssize_t)strlen(s);
  close(fd);
  return ok;
}

const char* dataDir();

// ---------------------------------------------------------------- Ecran (framebuffer)
static int fbFd = -1;
static uint8_t* fbMem = nullptr;
static size_t fbSize = 0;
static fb_var_screeninfo vinfo;
static fb_fix_screeninfo finfo;
static int rotation = 0;  // 0..3, quart de tour dans le sens horaire
static int ttyFd = -1;
static std::string fbReal;  // chemin reel du framebuffer (/dev/fb_lcd est un lien)    // console mise en mode graphique

// Ecran LCD : /dev/fb_lcd, sinon le framebuffer dont le nom evoque le ST7789, sinon /dev/fb0
static std::string findFramebuffer() {
  if (const char* e = getenv("CYDV_FB")) return e;
  if (fileExists("/dev/fb_lcd")) return "/dev/fb_lcd";
  FILE* f = fopen("/proc/fb", "r");
  if (f) {
    char line[128];
    while (fgets(line, sizeof(line), f)) {
      int n;
      char name[100];
      if (sscanf(line, "%d %99[^\n]", &n, name) != 2) continue;
      for (char* p = name; *p; p++) *p = (char)tolower((unsigned char)*p);
      if (strstr(name, "st7789") || strstr(name, "mipi") || strstr(name, "panel") ||
          strstr(name, "lcd")) {
        fclose(f);
        return "/dev/fb" + std::to_string(n);
      }
    }
    fclose(f);
  }
  return "/dev/fb0";
}

static bool openFramebuffer() {
  std::string dev = findFramebuffer();
  fbFd = open(dev.c_str(), O_RDWR);
  if (fbFd < 0) {
    fprintf(stderr, "cyd-vault : ecran %s inaccessible (%s)\n", dev.c_str(), strerror(errno));
    return false;
  }
  if (ioctl(fbFd, FBIOGET_VSCREENINFO, &vinfo) || ioctl(fbFd, FBIOGET_FSCREENINFO, &finfo) ||
      (vinfo.bits_per_pixel != 16 && vinfo.bits_per_pixel != 32)) {
    fprintf(stderr, "cyd-vault : format d'ecran non gere (%s)\n", dev.c_str());
    return false;
  }
  fbSize = (size_t)finfo.line_length * vinfo.yres;
  void* m = mmap(nullptr, fbSize, PROT_READ | PROT_WRITE, MAP_SHARED, fbFd, 0);
  if (m == MAP_FAILED) {
    fprintf(stderr, "cyd-vault : mmap %s impossible\n", dev.c_str());
    return false;
  }
  fbMem = (uint8_t*)m;
  char real[PATH_MAX];
  if (realpath(dev.c_str(), real)) fbReal = real;
  if (const char* r = getenv("CYDV_ROTATE")) rotation = atoi(r) & 3;
  else if (vinfo.xres < vinfo.yres) rotation = 1;  // ecran expose en portrait
  fprintf(stderr, "cyd-vault : ecran %s %ux%u, %u bits, rotation %d\n", dev.c_str(), vinfo.xres,
          vinfo.yres, vinfo.bits_per_pixel, rotation);
  return true;
}

// La console ne dessine plus sur l'ecran tant que l'application tourne
static void consoleGraphics(bool on) {
  if (getenv("CYDV_KEEP_CONSOLE")) return;
  if (on) {
    ttyFd = open("/dev/tty0", O_RDWR);
    if (ttyFd < 0) ttyFd = open("/dev/tty", O_RDWR);
    if (ttyFd >= 0 && ioctl(ttyFd, KDSETMODE, KD_GRAPHICS) != 0) {
      close(ttyFd);
      ttyFd = -1;
    }
  } else if (ttyFd >= 0) {
    ioctl(ttyFd, KDSETMODE, KD_TEXT);
    // La console ne se redessine pas seule : aller-retour vers une autre console
    vt_stat vs;
    if (ioctl(ttyFd, VT_GETSTATE, &vs) == 0) {
      int cur = vs.v_active, other = cur == 1 ? 2 : 1;
      if (ioctl(ttyFd, VT_ACTIVATE, other) == 0) {
        ioctl(ttyFd, VT_WAITACTIVE, other);
        ioctl(ttyFd, VT_ACTIVATE, cur);
        ioctl(ttyFd, VT_WAITACTIVE, cur);
      }
    }
    close(ttyFd);
    ttyFd = -1;
  }
}

static inline void putPixel(int x, int y, uint16_t c565) {
  int dx, dy;
  switch (rotation) {
    case 1: dx = (int)vinfo.xres - 1 - y; dy = x; break;
    case 2: dx = (int)vinfo.xres - 1 - x; dy = (int)vinfo.yres - 1 - y; break;
    case 3: dx = y; dy = (int)vinfo.yres - 1 - x; break;
    default: dx = x; dy = y;
  }
  if (dx < 0 || dy < 0 || dx >= (int)vinfo.xres || dy >= (int)vinfo.yres) return;
  dx += vinfo.xoffset;
  dy += vinfo.yoffset;
  uint8_t* p = fbMem + (size_t)dy * finfo.line_length;
  if (vinfo.bits_per_pixel == 16) {
    ((uint16_t*)p)[dx] = c565;
  } else {
    uint32_t r = (c565 >> 11) & 0x1F, g = (c565 >> 5) & 0x3F, b = c565 & 0x1F;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    ((uint32_t*)p)[dx] = (r << vinfo.red.offset) | (g << vinfo.green.offset) |
                         (b << vinfo.blue.offset) | (vinfo.transp.length ? 0xFFu << vinfo.transp.offset : 0);
  }
}

void present(lgfx::LGFX_Sprite& img) {
  if (!fbMem) return;
  // Image 16 bits de LovyanGFX : RGB565 octets inverses
  const uint16_t* src = (const uint16_t*)img.getBuffer();
  int w = img.width(), h = img.height();
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      uint16_t v = src[y * w + x];
      putPixel(x, y, (uint16_t)((v >> 8) | (v << 8)));
    }
  // Le pilote de l'ecran n'envoie l'image au panneau que sur demande : ioctl d'affichage
  // de CardPuterZeroOS (GH0ST_FBIO_PRESENT), sinon le "pan" standard du framebuffer
  if (ioctl(fbFd, _IO('F', 0xC0)) != 0) ioctl(fbFd, FBIOPAN_DISPLAY, &vinfo);
}

static void clearScreen() {
  if (fbMem) memset(fbMem, 0, fbSize);
}

// Retroeclairage : /sys/class/backlight/*/bl_power (0 = allume, 4 = eteint)
void backlight(bool on) {
  DIR* d = opendir("/sys/class/backlight");
  if (!d) return;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    std::string p = std::string("/sys/class/backlight/") + e->d_name + "/bl_power";
    writeText(p.c_str(), on ? "0" : "4");
  }
  closedir(d);
}

// ---------------------------------------------------------------- Clavier (evdev)
static std::vector<int> kbFds;
static std::vector<int> builtinFds;  // clavier de la carte (tca8418)
static bool ttyInput = false;
static termios ttySaved;
static bool shift = false, caps = false, ctrl = false;

static bool isKeyboard(int fd) {
  uint8_t bits[KEY_MAX / 8 + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
  auto has = [&](int k) { return bits[k / 8] & (1 << (k % 8)); };
  return has(KEY_A) && has(KEY_Z) && has(KEY_ENTER);
}

// Tous les claviers (celui de la carte et un clavier USB eventuel), saisis en exclusivite :
// le mot de passe maitre ne s'affiche pas sur la console cachee derriere l'application
static void openKeyboards() {
  std::vector<std::string> paths;
  if (const char* e = getenv("CYDV_KBD")) {
    paths.push_back(e);
  } else {
    DIR* d = opendir("/dev/input");
    if (d) {
      while (dirent* e = readdir(d))
        if (strncmp(e->d_name, "event", 5) == 0) paths.push_back(std::string("/dev/input/") + e->d_name);
      closedir(d);
    }
  }
  for (auto& p : paths) {
    int fd = open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    if (!isKeyboard(fd)) { close(fd); continue; }
    char name[96] = "?";
    ioctl(fd, EVIOCGNAME(sizeof(name)), name);
    if (!getenv("CYDV_NO_GRAB") && ioctl(fd, EVIOCGRAB, 1) != 0) {
      // Deja reserve (lanceur de la carte) : les touches n'arriveraient jamais
      fprintf(stderr, "cyd-vault : clavier %s (%s) deja reserve par un autre programme\n", p.c_str(), name);
      close(fd);
      continue;
    }
    fprintf(stderr, "cyd-vault : clavier %s (%s)\n", p.c_str(), name);
    kbFds.push_back(fd);
    // Clavier de la carte, ou sa copie fournie par le lanceur (meme codes) : tout clavier
    // qui n'est ni USB ni Bluetooth
    input_id id = {};
    ioctl(fd, EVIOCGID, &id);
    if (strstr(name, "tca8418") || (id.bustype != BUS_USB && id.bustype != BUS_BLUETOOTH))
      builtinFds.push_back(fd);
  }
}

// Disposition QWERTY (touches imprimees sur le clavier de la carte)
static int keyChar(int code, bool up) {
  static const struct { int code; char lo, hi; } T[] = {
      {KEY_1, '1', '!'}, {KEY_2, '2', '@'}, {KEY_3, '3', '#'}, {KEY_4, '4', '$'},
      {KEY_5, '5', '%'}, {KEY_6, '6', '^'}, {KEY_7, '7', '&'}, {KEY_8, '8', '*'},
      {KEY_9, '9', '('}, {KEY_0, '0', ')'}, {KEY_MINUS, '-', '_'}, {KEY_EQUAL, '=', '+'},
      {KEY_LEFTBRACE, '[', '{'}, {KEY_RIGHTBRACE, ']', '}'}, {KEY_BACKSLASH, '\\', '|'},
      {KEY_SEMICOLON, ';', ':'}, {KEY_APOSTROPHE, '\'', '"'}, {KEY_GRAVE, '`', '~'},
      {KEY_COMMA, ',', '<'}, {KEY_DOT, '.', '>'}, {KEY_SLASH, '/', '?'}, {KEY_SPACE, ' ', ' '},
      {KEY_KP0, '0', '0'}, {KEY_KP1, '1', '1'}, {KEY_KP2, '2', '2'}, {KEY_KP3, '3', '3'},
      {KEY_KP4, '4', '4'}, {KEY_KP5, '5', '5'}, {KEY_KP6, '6', '6'}, {KEY_KP7, '7', '7'},
      {KEY_KP8, '8', '8'}, {KEY_KP9, '9', '9'}, {KEY_KPMINUS, '-', '-'}, {KEY_KPPLUS, '+', '+'},
      {KEY_KPASTERISK, '*', '*'}, {KEY_KPSLASH, '/', '/'}, {KEY_KPDOT, '.', '.'},
  };
  static const char ROW1[] = "qwertyuiop", ROW2[] = "asdfghjkl", ROW3[] = "zxcvbnm";
  char c = 0;
  if (code >= KEY_Q && code <= KEY_P) c = ROW1[code - KEY_Q];
  else if (code >= KEY_A && code <= KEY_L) c = ROW2[code - KEY_A];
  else if (code >= KEY_Z && code <= KEY_M) c = ROW3[code - KEY_Z];
  if (c) return up != caps ? c - 32 : c;
  for (auto& t : T)
    if (t.code == code) return up ? t.hi : t.lo;
  return 0;
}

// Clavier de la carte : le noyau applique lui-meme la couche Sym (symboles en bleu) et envoie
// un code deja traduit, hors de la numerotation habituelle (Sym+T = 72, "8" du pave numerique).
// Table de zeroterm (github.com/xnohat/zeroterm, src/input.c)
static int symChar(int code) {
  static const struct { int code; char ch; } SYM[] = {
      {26, '!'}, {27, '@'}, {39, '#'}, {40, '$'}, {41, '%'}, {43, '^'}, {51, '&'}, {52, '*'},
      {53, '('}, {94, ')'}, {55, '~'}, {69, '`'}, {70, '_'}, {71, '-'}, {72, '+'}, {73, '='},
      {74, '['}, {75, ']'}, {76, '{'}, {77, '}'}, {79, ';'}, {80, ':'}, {81, '\''}, {82, '"'},
      {83, '<'}, {85, '>'}, {86, '\\'}, {89, '|'}, {90, ','}, {91, '.'}, {92, '/'}, {93, '?'},
  };
  for (auto& t : SYM)
    if (t.code == code) return t.ch;
  return 0;
}

static int translate(int code) {
  switch (code) {
    case KEY_ENTER: case KEY_KPENTER: return K_ENTER;
    case KEY_ESC: return K_ESC;
    case KEY_BACKSPACE: return K_BS;
    case KEY_DELETE: return K_DEL;
    case KEY_TAB: return K_TAB;
    case KEY_UP: return K_UP;
    case KEY_DOWN: return K_DOWN;
    case KEY_LEFT: return K_LEFT;
    case KEY_RIGHT: return K_RIGHT;
  }
  if (ctrl) return 0;
  return keyChar(code, shift);
}

// Diagnostic du clavier : CYDV_KEYDEBUG=1, ou fichier "keydebug" dans le dossier des donnees
// (pratique quand le programme est lance par le menu : messages dans le journal)
static bool keyDebug() {
  static int on = -1;
  if (on < 0) on = getenv("CYDV_KEYDEBUG") || fileExists((std::string(dataDir()) + "/keydebug").c_str());
  return on;
}

static int readEvdev(int fd) {
  bool builtin = std::find(builtinFds.begin(), builtinFds.end(), fd) != builtinFds.end();
  input_event ev;
  while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
    if (ev.type != EV_KEY) continue;
    int c = ev.code;
    if (keyDebug())
      fprintf(stderr, "cyd-vault : touche code %d valeur %d%s\n", c, ev.value, builtin ? " (carte)" : "");
    if (c == KEY_LEFTSHIFT || c == KEY_RIGHTSHIFT) { shift = ev.value != 0; continue; }
    if (c == KEY_LEFTCTRL || c == KEY_RIGHTCTRL) { ctrl = ev.value != 0; continue; }
    if (c == KEY_CAPSLOCK) { if (ev.value == 1) caps = !caps; continue; }
    if (ev.value == 0) continue;  // relachement ; 1 = appui, 2 = repetition
    if (builtin && (c == KEY_CD || c == KEY_DVD)) continue;  // touches Sym et Fn
    int k = builtin && !ctrl ? symChar(c) : 0;
    if (!k) k = translate(c);
    if (k) return k;
  }
  return 0;
}

// Sans clavier evdev (essai par SSH) : lecture de la console en mode brut
static void ttyRaw() {
  if (!isatty(0) || tcgetattr(0, &ttySaved) != 0) return;
  termios t = ttySaved;
  cfmakeraw(&t);
  t.c_oflag |= OPOST;
  tcsetattr(0, TCSANOW, &t);
  ttyInput = true;
}

static int readTty() {
  unsigned char c;
  if (read(0, &c, 1) != 1) return 0;
  if (c == 3) { stopFlag = 1; return -1; }  // Ctrl+C
  if (c == '\r' || c == '\n') return K_ENTER;
  if (c == 127 || c == 8) return K_BS;
  if (c == '\t') return K_TAB;
  if (c != 27) return c >= 32 && c < 127 ? c : 0;
  pollfd p = {0, POLLIN, 0};
  if (poll(&p, 1, 40) <= 0) return K_ESC;
  unsigned char s[3] = {};
  if (read(0, s, 1) != 1 || (s[0] != '[' && s[0] != 'O')) return K_ESC;
  if (read(0, s + 1, 1) != 1) return K_ESC;
  switch (s[1]) {
    case 'A': return K_UP;
    case 'B': return K_DOWN;
    case 'C': return K_RIGHT;
    case 'D': return K_LEFT;
    case '3': return read(0, s + 2, 1) == 1 ? K_DEL : 0;
  }
  return 0;
}

int readKey(int timeoutMs) {
  int64_t end = 0;
  if (timeoutMs >= 0) {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    end = ts.tv_sec * 1000LL + ts.tv_nsec / 1000000 + timeoutMs;
  }
  for (;;) {
    if (stopFlag) return -1;
    std::vector<pollfd> fds;
    for (int fd : kbFds) fds.push_back({fd, POLLIN, 0});
    if (ttyInput) fds.push_back({0, POLLIN, 0});
    int wait = -1;
    if (timeoutMs >= 0) {
      timespec ts;
      clock_gettime(CLOCK_MONOTONIC, &ts);
      int64_t left = end - (ts.tv_sec * 1000LL + ts.tv_nsec / 1000000);
      if (left <= 0) return 0;
      wait = (int)left;
    }
    int r = poll(fds.data(), fds.size(), wait);
    if (r < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (r == 0) return 0;
    for (auto& p : fds) {
      if (ttyInput && p.fd == 0 && (p.revents & (POLLHUP | POLLERR | POLLNVAL)) && !(p.revents & POLLIN)) {
        ttyInput = false;  // terminal SSH ferme
        if (kbFds.empty()) return -1;
        continue;
      }
      if (!(p.revents & POLLIN)) continue;
      int k = (ttyInput && p.fd == 0) ? readTty() : readEvdev(p.fd);
      if (k) return k;
    }
  }
}

// ---------------------------------------------------------------- Lanceur de la carte
static bool isLauncher(const char* comm) {
  return !strcmp(comm, "gh0st") || !strncmp(comm, "M5CardputerZer", 14) || !strncmp(comm, "APPLaunch", 9);
}

// Lanceur (gh0st ou APPLaunch) en marche, et CYD Vault lance par lui ou non
static bool launcherRunning(bool& isParent) {
  isParent = false;
  pid_t pid = getppid();
  for (int depth = 0; pid > 1 && depth < 16; depth++) {
    char path[64], comm[64] = "", line[256];
    snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
    readLine(path, comm, sizeof(comm));
    if (isLauncher(comm)) { isParent = true; return true; }
    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    pid_t pp = 0;
    FILE* f = fopen(path, "r");
    if (!f) break;
    if (fgets(line, sizeof(line), f)) {
      const char* q = strrchr(line, ')');
      if (q) sscanf(q + 1, " %*c %d", &pp);
    }
    fclose(f);
    pid = pp;
  }
  DIR* d = opendir("/proc");
  if (!d) return false;
  bool found = false;
  while (!found) {
    dirent* e = readdir(d);
    if (!e) break;
    if (atoi(e->d_name) <= 1) continue;
    char comm[64] = "";
    readLine((std::string("/proc/") + e->d_name + "/comm").c_str(), comm, sizeof(comm));
    found = isLauncher(comm);
  }
  closedir(d);
  return found;
}

// ---------------------------------------------------------------- Demarrage et arret
static void restoreRadios();
bool init(int, char**) {
  struct sigaction sa = {};
  sa.sa_handler = onSignal;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  signal(SIGHUP, SIG_IGN);  // perte de la connexion SSH : le programme continue sur la carte
  signal(SIGPIPE, SIG_IGN);
  bool fromLauncher;
  if (launcherRunning(fromLauncher) && !fromLauncher && !getenv("CYDV_FORCE")) {
    fprintf(stderr,
            "cyd-vault : le lanceur de la carte (gh0st) utilise deja l'ecran et le clavier.\n"
            "  Lancez CYD Vault depuis le menu de la carte (installation : ./install.sh),\n"
            "  Messages du programme lance par le menu : journalctl --user -n 50\n");
    return false;
  }
  if (!openFramebuffer()) return false;
  openKeyboards();
  if (kbFds.empty()) {
    ttyRaw();
    if (!ttyInput) {
      fprintf(stderr, "cyd-vault : aucun clavier trouve (droits sur /dev/input ?)\n");
      return false;
    }
  }
  consoleGraphics(true);
  backlight(true);
  clearScreen();
  return true;
}

void shutdown() {
  clearScreen();
  backlight(true);
  consoleGraphics(false);
  for (int fd : kbFds) {
    ioctl(fd, EVIOCGRAB, 0);
    close(fd);
  }
  kbFds.clear();
  if (ttyInput) tcsetattr(0, TCSANOW, &ttySaved);
  releaseMedia();
  hidEnd();
  restoreRadios();
}

// ---------------------------------------------------------------- Donnees
const char* dataDir() {
  static std::string dir;
  if (!dir.empty()) return dir.c_str();
  if (const char* e = getenv("CYDV_DIR")) dir = e;
  else if (geteuid() == 0) dir = "/var/lib/cyd-vault";
  else {
    const char* home = getenv("HOME");
    if (!home) home = getpwuid(getuid())->pw_dir;
    dir = std::string(home) + "/.local/share/cyd-vault";
    mkdir((std::string(home) + "/.local").c_str(), 0700);
    mkdir((std::string(home) + "/.local/share").c_str(), 0700);
  }
  mkdir(dir.c_str(), 0700);
  chmod(dir.c_str(), 0700);
  return dir.c_str();
}

// ---------------------------------------------------------------- Batterie
int batteryPercent(bool& charging) {
  charging = false;
  DIR* d = opendir("/sys/class/power_supply");
  if (!d) return -1;
  int pct = -1;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    std::string base = std::string("/sys/class/power_supply/") + e->d_name;
    char v[32];
    if (!readLine((base + "/type").c_str(), v, sizeof(v)) || strcmp(v, "Battery") != 0) continue;
    if (readLine((base + "/capacity").c_str(), v, sizeof(v))) pct = atoi(v);
    if (readLine((base + "/status").c_str(), v, sizeof(v)))
      charging = strcmp(v, "Charging") == 0 || strcmp(v, "Full") == 0;
    break;
  }
  closedir(d);
  return pct > 100 ? 100 : pct;
}

// ---------------------------------------------------------------- Radios
// Lance depuis une connexion SSH : couper le Wi-Fi couperait la connexion
bool remoteSession() {
  if (getenv("SSH_CONNECTION") || getenv("SSH_TTY") || getenv("SUDO_SSH")) return true;
  pid_t pid = getppid();
  for (int depth = 0; pid > 1 && depth < 16; depth++) {
    char path[64], comm[64] = "", line[256];
    snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
    readLine(path, comm, sizeof(comm));
    if (!strncmp(comm, "sshd", 4) || !strcmp(comm, "dropbear") || !strcmp(comm, "mosh-server"))
      return true;
    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    pid_t pp = 0;
    FILE* f = fopen(path, "r");
    if (!f) break;
    if (fgets(line, sizeof(line), f)) {
      const char* q = strrchr(line, ')');
      if (q) sscanf(q + 1, " %*c %d", &pp);
    }
    fclose(f);
    pid = pp;
  }
  return false;
}

int radioState() {
  DIR* d = opendir("/sys/class/rfkill");
  if (!d) return -1;
  int found = 0, active = 0;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    std::string base = std::string("/sys/class/rfkill/") + e->d_name;
    char soft[8] = "0", hard[8] = "0";
    readLine((base + "/soft").c_str(), soft, sizeof(soft));
    readLine((base + "/hard").c_str(), hard, sizeof(hard));
    found++;
    if (atoi(soft) == 0 && atoi(hard) == 0) active++;
  }
  closedir(d);
  if (!found) return -1;
  return active ? 1 : 0;
}

// Radios actives avant la coupure (index rfkill), rallumees a la sortie du programme :
// sinon la coupure survit a l'arret et au redemarrage (systemd-rfkill la memorise)
static std::vector<uint32_t> radiosWereOn;

static bool rfkillWrite(uint32_t idx, uint8_t op, uint8_t type, uint8_t soft) {
  int fd = open("/dev/rfkill", O_WRONLY | O_CLOEXEC);
  if (fd < 0) return false;
  rfkill_event ev = {};
  ev.idx = idx;
  ev.type = type;
  ev.op = op;
  ev.soft = soft;
  bool ok = write(fd, &ev, sizeof(ev)) >= 8;  // taille minimale acceptee par le noyau
  close(fd);
  return ok;
}

bool blockRadios() {
  DIR* d = opendir("/sys/class/rfkill");
  if (d) {
    while (dirent* e = readdir(d)) {
      unsigned idx;
      if (sscanf(e->d_name, "rfkill%u", &idx) != 1) continue;
      char soft[8] = "1";
      std::string p = std::string("/sys/class/rfkill/") + e->d_name + "/soft";
      readLine(p.c_str(), soft, sizeof(soft));
      if (atoi(soft) == 0 && std::find(radiosWereOn.begin(), radiosWereOn.end(), idx) == radiosWereOn.end())
        radiosWereOn.push_back(idx);
    }
    closedir(d);
  }
  return rfkillWrite(0, RFKILL_OP_CHANGE_ALL, RFKILL_TYPE_ALL, 1);
}

static void restoreRadios() {
  for (uint32_t idx : radiosWereOn) rfkillWrite(idx, RFKILL_OP_CHANGE, RFKILL_TYPE_ALL, 0);
  radiosWereOn.clear();
}

// ---------------------------------------------------------------- Horloge
bool setClock(int64_t utc) {
  timeval tv = {(time_t)utc, 0};
  if (settimeofday(&tv, nullptr) != 0) return false;
  int fd = open("/dev/rtc0", O_RDWR | O_CLOEXEC);
  if (fd >= 0) {
    time_t t = (time_t)utc;
    tm g;
    gmtime_r(&t, &g);
    rtc_time r = {};
    r.tm_sec = g.tm_sec;
    r.tm_min = g.tm_min;
    r.tm_hour = g.tm_hour;
    r.tm_mday = g.tm_mday;
    r.tm_mon = g.tm_mon;
    r.tm_year = g.tm_year;
    ioctl(fd, RTC_SET_TIME, &r);
    close(fd);
  }
  return true;
}

// ---------------------------------------------------------------- Cles USB
static std::vector<std::string> ourMounts;

static bool mountedDevice(const char* dev) {
  FILE* f = fopen("/proc/mounts", "r");
  if (!f) return false;
  char line[512];
  bool found = false;
  size_t n = strlen(dev);
  while (!found && fgets(line, sizeof(line), f)) found = strncmp(line, dev, n) == 0 && line[n] == ' ';
  fclose(f);
  return found;
}

// Monte les partitions des disques USB (sdX) qui ne le sont pas encore
static void mountUsb() {
  if (geteuid() != 0) return;
  DIR* d = opendir("/sys/class/block");
  if (!d) return;
  mkdir("/run/cyd-vault", 0700);
  std::vector<std::string> names;
  while (dirent* e = readdir(d))
    if (strncmp(e->d_name, "sd", 2) == 0) names.push_back(e->d_name);
  closedir(d);
  for (auto& n : names) {
    std::string dev = "/dev/" + n;
    if (mountedDevice(dev.c_str())) continue;
    std::string mp = "/run/cyd-vault/" + n;
    mkdir(mp.c_str(), 0700);
    unsigned long fl = MS_NOSUID | MS_NODEV | MS_NOEXEC;
    if (mount(dev.c_str(), mp.c_str(), "vfat", fl, "umask=077") == 0 ||
        mount(dev.c_str(), mp.c_str(), "exfat", fl, "umask=077") == 0 ||
        mount(dev.c_str(), mp.c_str(), "ext4", fl, "") == 0)
      ourMounts.push_back(mp);
    else
      rmdir(mp.c_str());
  }
}

int listMedia(Media* out, int max) {
  mountUsb();
  int n = 0;
  FILE* f = fopen("/proc/mounts", "r");
  if (f) {
    char line[512];
    while (n < max - 1 && fgets(line, sizeof(line), f)) {
      char dev[160], mp[160];
      if (sscanf(line, "%159s %159s", dev, mp) != 2) continue;
      if (strncmp(mp, "/media/", 7) && strncmp(mp, "/mnt/", 5) && strncmp(mp, "/run/media/", 11) &&
          strncmp(mp, "/run/cyd-vault/", 15) && strcmp(mp, "/mnt") != 0)
        continue;
      if (access(mp, W_OK | R_OK) != 0) continue;
      snprintf(out[n].path, sizeof(out[n].path), "%s", mp);
      const char* base = strrchr(dev, '/');
      snprintf(out[n].label, sizeof(out[n].label), "USB %.40s", base ? base + 1 : dev);
      n++;
    }
    fclose(f);
  }
  std::string in = std::string(dataDir()) + "/sauvegardes";
  mkdir(in.c_str(), 0700);
  snprintf(out[n].path, sizeof(out[n].path), "%s", in.c_str());
  snprintf(out[n].label, sizeof(out[n].label), "INTERNE (meme carte)");
  return n + 1;
}

void releaseMedia() {
  sync();
  for (auto& mp : ourMounts) {
    umount2(mp.c_str(), 0);
    rmdir(mp.c_str());
  }
  ourMounts.clear();
}

// ---------------------------------------------------------------- Clavier USB (gadget HID)
static int hidFd = -1;
static uint8_t hidLeds = 0;
static bool gadgetUp = false;

static const char* gadgetScript() {
  if (const char* e = getenv("CYDV_USB_SCRIPT")) return e;
  static const char* P[] = {"/usr/local/lib/cyd-vault/usb-gadget.sh", "./usb-gadget.sh"};
  for (auto p : P)
    if (fileExists(p)) return p;
  return nullptr;
}

bool hidSupported() { return fileExists("/dev/hidg0") || gadgetScript() != nullptr; }

static bool udcConfigured() {
  DIR* d = opendir("/sys/class/udc");
  if (!d) return false;
  bool ok = false;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    char v[32];
    std::string p = std::string("/sys/class/udc/") + e->d_name + "/state";
    if (readLine(p.c_str(), v, sizeof(v)) && strcmp(v, "configured") == 0) ok = true;
  }
  closedir(d);
  return ok;
}

static void hidPollLeds() {
  uint8_t b[8];
  ssize_t n;
  while (hidFd >= 0 && (n = read(hidFd, b, sizeof(b))) > 0) hidLeds = b[n - 1];
}

bool hidBegin(uint32_t timeoutMs) {
  if (!fileExists("/dev/hidg0")) {
    const char* s = gadgetScript();
    if (!s) return false;
    std::string cmd = std::string(s) + " up >/dev/null 2>&1";
    if (system(cmd.c_str()) != 0) return false;
    gadgetUp = true;
  }
  timespec t0, t;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  for (;;) {
    if (hidFd < 0) hidFd = open("/dev/hidg0", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (hidFd >= 0 && udcConfigured()) break;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 > (long)timeoutMs) return false;
    if (stopFlag) return false;
    usleep(100000);
  }
  usleep(300000);  // le PC envoie l'etat des voyants juste apres
  hidPollLeds();
  return true;
}

bool hidCapsLock() {
  hidPollLeds();
  return hidLeds & 0x02;
}

bool hidReport(uint8_t mod, uint8_t key) {
  if (hidFd < 0) return false;
  uint8_t r[8] = {mod, 0, key, 0, 0, 0, 0, 0};
  for (int i = 0; i < 200; i++) {
    if (write(hidFd, r, sizeof(r)) == (ssize_t)sizeof(r)) {
      usleep(12000);
      return true;
    }
    if (errno != EAGAIN) return false;
    usleep(5000);
  }
  return false;
}

void hidEnd() {
  if (hidFd >= 0) close(hidFd);
  hidFd = -1;
  if (gadgetUp) {
    const char* s = gadgetScript();
    if (s) {
      std::string cmd = std::string(s) + " down >/dev/null 2>&1";
      if (system(cmd.c_str()) != 0) {}
    }
    gadgetUp = false;
  }
}

}  // namespace plat
