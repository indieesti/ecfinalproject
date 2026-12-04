/*
  Two-Player Morse Code Game
  Board: Arduino Uno R3 (ATmega328P), powered by USB.
  In the Arduino IDE choose Tools > Board > Arduino Uno.

  Pins (match the Uno wiring map):
    2  - Pmod A pin 3 (CLK)    Player A's keyboard clock (interrupt pin)
    3  - Pmod B pin 3 (CLK)    Player B's keyboard clock (interrupt pin)
    4  - Player A's key line   (R2 10k pull-down to GND)
    5  - R4 220 ohm -> green LED -> GND   (correct)
    6  - R5 220 ohm -> red LED   -> GND   (wrong)
    7  - Player B's key line   (R3 10k pull-down to GND)
    8  - Pmod A pin 1 (DATA)
    9  - Pmod B pin 1 (DATA)
    10 - Reset button S2, other leg to GND (no resistor needed)
    5V - red +5V wire, plus pin 6 (VCC) on both Pmods
    GND- shared ground, plus pin 5 (GND) on both Pmods

  How a round works:
    1. Whoever taps their key first is the sender.
    2. The sender keys a word in Morse. Their key also flashes the
       other player's yellow LED directly through the transistor.
    3. 2.5 seconds of silence ends the word.
    4. The receiver types the guess on their keyboard and presses Enter.
    5. The green (match) or red (no match) LED turns on and stays on.
    6. Press the reset button to turn the light off and start the next round.
       Pressing reset in the middle of a round cancels that round.

  Open Tools > Serial Monitor at 9600 baud to watch what the
  Arduino decodes and what the receiver types. Handy for testing.
*/

// ---------------- Pins ----------------
const uint8_t KB_A_CLK    = 2;
const uint8_t KB_B_CLK    = 3;
const uint8_t KEY_A_PIN   = 4;
const uint8_t GREEN_PIN   = 5;
const uint8_t RED_PIN     = 6;
const uint8_t KEY_B_PIN   = 7;
const uint8_t KB_A_DATA   = 8;
const uint8_t KB_B_DATA   = 9;
const uint8_t RESET_PIN   = 10;

// ---------------- Timing (milliseconds) ----------------
// Adjust these if players key faster or slower.
const unsigned long DEBOUNCE_MS   = 20;    // ignore button bounce shorter than this
const unsigned long DOT_MAX_MS    = 400;   // press shorter than this = dot, longer = dash
const unsigned long LETTER_GAP_MS = 700;   // pause longer than this = next letter
const unsigned long WORD_END_MS   = 2500;  // pause longer than this = word finished

// true  = players must take turns (the receiver sends next)
// false = whoever taps first sends, every round
const bool ALTERNATE_TURNS = true;

const uint8_t MAX_WORD = 20;

// ---------------- Data types ----------------
// These are defined before any function so the Arduino IDE knows about them
// when it builds its list of functions.
struct Button {
  uint8_t pin;
  bool activeLow;         // true if pressing the button reads LOW
  bool stable;            // debounced state: true = pressed
  bool lastRaw;
  unsigned long lastChange;
};

Button keyA     = {KEY_A_PIN, false, false, false, 0};  // pull-down: pressed = HIGH
Button keyB     = {KEY_B_PIN, false, false, false, 0};
Button resetBtn = {RESET_PIN, true,  false, false, 0};  // pull-up:   pressed = LOW

// Each keyboard sends 11 bits per byte: start, 8 data bits, parity, stop.
// The keyboard drives the clock; we read DATA on each falling clock edge.
const uint8_t PS2_BUF = 16;

struct PS2Port {
  uint8_t dataPin;
  volatile uint16_t bits;
  volatile uint8_t count;
  volatile unsigned long lastBitMs;
  volatile uint8_t buf[PS2_BUF];
  volatile uint8_t head;
  volatile uint8_t tail;
  bool breakCode;   // last byte was 0xF0 (key released)
  bool extended;    // last byte was 0xE0 (extended key)
};

PS2Port kbA = {KB_A_DATA, 0, 0, 0, {0}, 0, 0, false, false};
PS2Port kbB = {KB_B_DATA, 0, 0, 0, {0}, 0, 0, false, false};

// Function declarations (so the IDE does not have to guess them)
int8_t updateButton(Button &b);
void ps2ClockEdge(PS2Port &p);
bool ps2ReadByte(PS2Port &p, uint8_t &code);
char readKeyboard(PS2Port &p);
void flushKeyboard(PS2Port &p);

// ---------------- Morse table ----------------
const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
const char* const MORSE[] = {
  ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
  "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-",
  "..-", "...-", ".--", "-..-", "-.--", "--..",
  "-----", ".----", "..---", "...--", "....-",
  ".....", "-....", "--...", "---..", "----."
};

char decodeMorse(const char* code) {
  for (uint8_t i = 0; i < sizeof(LETTERS) - 1; i++) {
    if (strcmp(code, MORSE[i]) == 0) return LETTERS[i];
  }
  return '?';  // pattern not recognized
}

// ---------------- Button debounce ----------------
// Returns +1 when newly pressed, -1 when newly released, 0 otherwise.
int8_t updateButton(Button &b) {
  bool raw = (digitalRead(b.pin) == HIGH) != b.activeLow;
  unsigned long now = millis();
  if (raw != b.lastRaw) {
    b.lastRaw = raw;
    b.lastChange = now;
  }
  if (raw != b.stable && now - b.lastChange >= DEBOUNCE_MS) {
    b.stable = raw;
    return raw ? 1 : -1;
  }
  return 0;
}

// ---------------- PS/2 keyboard reading ----------------
void ps2ClockEdge(PS2Port &p) {
  unsigned long now = millis();
  if (now - p.lastBitMs > 2) {   // a long gap means a new byte is starting
    p.count = 0;
    p.bits = 0;
  }
  p.lastBitMs = now;
  if (digitalRead(p.dataPin)) p.bits |= (uint16_t)1 << p.count;
  p.count++;
  if (p.count == 11) {
    uint8_t code = (p.bits >> 1) & 0xFF;   // drop start bit, keep 8 data bits
    uint8_t next = (p.head + 1) % PS2_BUF;
    if (next != p.tail) {                  // store unless the buffer is full
      p.buf[p.head] = code;
      p.head = next;
    }
    p.count = 0;
    p.bits = 0;
  }
}

void isrKeyboardA() { ps2ClockEdge(kbA); }
void isrKeyboardB() { ps2ClockEdge(kbB); }

bool ps2ReadByte(PS2Port &p, uint8_t &code) {
  noInterrupts();
  bool available = p.head != p.tail;
  if (available) {
    code = p.buf[p.tail];
    p.tail = (p.tail + 1) % PS2_BUF;
  }
  interrupts();
  return available;
}

// Translates PS/2 scan codes (set 2) into characters.
char scanToChar(uint8_t sc) {
  switch (sc) {
    case 0x1C: return 'A'; case 0x32: return 'B'; case 0x21: return 'C';
    case 0x23: return 'D'; case 0x24: return 'E'; case 0x2B: return 'F';
    case 0x34: return 'G'; case 0x33: return 'H'; case 0x43: return 'I';
    case 0x3B: return 'J'; case 0x42: return 'K'; case 0x4B: return 'L';
    case 0x3A: return 'M'; case 0x31: return 'N'; case 0x44: return 'O';
    case 0x4D: return 'P'; case 0x15: return 'Q'; case 0x2D: return 'R';
    case 0x1B: return 'S'; case 0x2C: return 'T'; case 0x3C: return 'U';
    case 0x2A: return 'V'; case 0x1D: return 'W'; case 0x22: return 'X';
    case 0x35: return 'Y'; case 0x1A: return 'Z';
    case 0x45: return '0'; case 0x16: return '1'; case 0x1E: return '2';
    case 0x26: return '3'; case 0x25: return '4'; case 0x2E: return '5';
    case 0x36: return '6'; case 0x3D: return '7'; case 0x3E: return '8';
    case 0x46: return '9';
    case 0x5A: return '\n';   // Enter
    case 0x66: return '\b';   // Backspace
    default:   return 0;      // any other key is ignored
  }
}

// Returns the next key the player pressed (not released), or 0 if none.
char readKeyboard(PS2Port &p) {
  uint8_t code;
  while (ps2ReadByte(p, code)) {
    if (code == 0xF0) { p.breakCode = true; continue; }
    if (code == 0xE0) { p.extended = true; continue; }
    bool wasRelease = p.breakCode;
    bool wasExtended = p.extended;
    p.breakCode = false;
    p.extended = false;
    if (wasRelease) continue;                    // ignore key releases
    if (wasExtended && code != 0x5A) continue;   // keypad Enter is E0 5A
    char c = scanToChar(code);
    if (c) return c;
  }
  return 0;
}

void flushKeyboard(PS2Port &p) {
  while (readKeyboard(p)) {}
}

// ---------------- Game state ----------------
enum State { WAIT_FOR_SENDER, RECORDING, WAIT_FOR_GUESS, SHOWING_RESULT };
State state = WAIT_FOR_SENDER;

char sender = 0;            // 'A' or 'B'
char nextSender = 0;        // used when ALTERNATE_TURNS is true; 0 = either player

char symbol[8];             // dots and dashes of the letter being keyed
uint8_t symbolLen = 0;
char sentWord[MAX_WORD + 1];
uint8_t wordLen = 0;
char guess[MAX_WORD + 1];
uint8_t guessLen = 0;

unsigned long pressStart = 0;
unsigned long lastRelease = 0;
bool keyDown = false;

void lightsOff() {
  digitalWrite(GREEN_PIN, LOW);
  digitalWrite(RED_PIN, LOW);
}

void startRound(char who, unsigned long now) {
  sender = who;
  symbolLen = 0; symbol[0] = '\0';
  wordLen = 0;   sentWord[0] = '\0';
  guessLen = 0;  guess[0] = '\0';
  keyDown = true;          // the press that started the round is the first signal
  pressStart = now;
  state = RECORDING;
  Serial.print(F("Player "));
  Serial.print(sender);
  Serial.println(F(" is sending..."));
}

void finishLetter() {
  if (symbolLen == 0) return;
  char letter = decodeMorse(symbol);
  if (wordLen < MAX_WORD) {
    sentWord[wordLen++] = letter;
    sentWord[wordLen] = '\0';
  }
  Serial.print(symbol);
  Serial.print(F(" = "));
  Serial.println(letter);
  symbolLen = 0;
  symbol[0] = '\0';
}

void announceTurn() {
  Serial.println();
  if (nextSender) {
    Serial.print(F("Player "));
    Serial.print(nextSender);
    Serial.println(F(", tap your key to send a word."));
  } else {
    Serial.println(F("Tap a key to send a word."));
  }
}

void setup() {
  Serial.begin(9600);

  pinMode(KEY_A_PIN, INPUT);          // R2 and R3 pull these low
  pinMode(KEY_B_PIN, INPUT);
  pinMode(RESET_PIN, INPUT_PULLUP);   // built-in pull-up; button connects to GND
  pinMode(KB_A_DATA, INPUT_PULLUP);
  pinMode(KB_B_DATA, INPUT_PULLUP);
  pinMode(KB_A_CLK, INPUT_PULLUP);
  pinMode(KB_B_CLK, INPUT_PULLUP);
  pinMode(GREEN_PIN, OUTPUT);
  pinMode(RED_PIN, OUTPUT);
  lightsOff();

  attachInterrupt(digitalPinToInterrupt(KB_A_CLK), isrKeyboardA, FALLING);
  attachInterrupt(digitalPinToInterrupt(KB_B_CLK), isrKeyboardB, FALLING);

  Serial.println(F("Morse game ready."));
  announceTurn();
}

void loop() {
  int8_t eventA = updateButton(keyA);
  int8_t eventB = updateButton(keyB);
  int8_t eventReset = updateButton(resetBtn);
  unsigned long now = millis();

  // The reset button clears the result light, or cancels a round in progress.
  if (eventReset == 1) {
    lightsOff();
    if (state == RECORDING || state == WAIT_FOR_GUESS) {
      Serial.println(F("Round cancelled."));
    }
    state = WAIT_FOR_SENDER;
    flushKeyboard(kbA);
    flushKeyboard(kbB);
    announceTurn();
    return;
  }

  switch (state) {

    case WAIT_FOR_SENDER:
      flushKeyboard(kbA);   // typing while nobody is sending is ignored
      flushKeyboard(kbB);
      if (eventA == 1 && (nextSender == 0 || nextSender == 'A')) {
        startRound('A', now);
      } else if (eventB == 1 && (nextSender == 0 || nextSender == 'B')) {
        startRound('B', now);
      }
      break;

    case RECORDING: {
      int8_t ev = (sender == 'A') ? eventA : eventB;   // only the sender's key counts
      flushKeyboard(kbA);
      flushKeyboard(kbB);

      if (ev == 1) {
        keyDown = true;
        pressStart = now;
      } else if (ev == -1 && keyDown) {
        keyDown = false;
        lastRelease = now;
        unsigned long length = now - pressStart;
        if (symbolLen < sizeof(symbol) - 1) {
          symbol[symbolLen++] = (length < DOT_MAX_MS) ? '.' : '-';
          symbol[symbolLen] = '\0';
        }
      }

      if (!keyDown) {
        unsigned long gap = now - lastRelease;
        if (symbolLen > 0 && gap > LETTER_GAP_MS) finishLetter();
        if (wordLen > 0 && symbolLen == 0 && gap > WORD_END_MS) {
          Serial.print(F("Word sent: "));
          Serial.println(sentWord);
          Serial.print(F("Player "));
          Serial.print(sender == 'A' ? 'B' : 'A');
          Serial.println(F(", type your guess and press Enter."));
          state = WAIT_FOR_GUESS;
        }
      }
      break;
    }

    case WAIT_FOR_GUESS: {
      PS2Port &receiverKb = (sender == 'A') ? kbB : kbA;
      PS2Port &senderKb   = (sender == 'A') ? kbA : kbB;
      flushKeyboard(senderKb);   // the sender's keyboard is ignored

      char c = readKeyboard(receiverKb);
      if (c == '\b') {
        if (guessLen > 0) guess[--guessLen] = '\0';
        Serial.print(F("Guess: ")); Serial.println(guess);
      } else if (c == '\n') {
        bool correct = strcmp(guess, sentWord) == 0;
        Serial.print(F("Guess \"")); Serial.print(guess);
        Serial.print(F("\" vs \"")); Serial.print(sentWord);
        Serial.println(correct ? F("\": CORRECT") : F("\": WRONG"));
        digitalWrite(correct ? GREEN_PIN : RED_PIN, HIGH);   // stays on until reset
        nextSender = ALTERNATE_TURNS ? (sender == 'A' ? 'B' : 'A') : 0;
        Serial.println(F("Press the reset button for the next round."));
        state = SHOWING_RESULT;
      } else if (c && guessLen < MAX_WORD) {
        guess[guessLen++] = c;
        guess[guessLen] = '\0';
        Serial.print(F("Guess: ")); Serial.println(guess);
      }
      break;
    }

    case SHOWING_RESULT:
      // The light stays on. Keys and keyboards are ignored until reset.
      flushKeyboard(kbA);
      flushKeyboard(kbB);
      break;
  }
}
