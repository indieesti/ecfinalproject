// ---------- Pins (from your wiring table) ----------
const int pinClkA = 2;
const int pinDataA = 8;
const int pinClkB = 3;
const int pinDataB = 9;
const int pinClickerA = 4;
const int pinClickerB = 7;
const int pinGreenLED = 5;
const int pinRedLED = 6;
const int pinReset = 10;

// ---------- Timing ----------
const unsigned long DEBOUNCE_MS   = 30;
const unsigned long DASH_MS       = 250;    // press this long or more = dash
const unsigned long LETTER_GAP_MS = 700;    // pause = letter finished
const unsigned long WORD_END_MS   = 1500;   // further pause after a letter = word finished
const unsigned long RESULT_MS     = 3000;   // how long the light stays on

const uint8_t MAX_LEN = 12;

// ---------- PS/2 keyboard ----------
struct PS2Port {
  int dataPin;
  volatile uint8_t bitCount;
  volatile uint8_t shift;
  volatile uint8_t received;
  volatile bool ready;
  volatile unsigned long lastBit;
  bool breakNext;
};

PS2Port kbA = {pinDataA, 0, 0, 0, false, 0, false};
PS2Port kbB = {pinDataB, 0, 0, 0, false, 0, false};

void ps2Handle(PS2Port &p) {
  unsigned long now = micros();
  if (now - p.lastBit > 1000) p.bitCount = 0;   // out of sync: start over
  p.lastBit = now;

  uint8_t bit = digitalRead(p.dataPin);
  if (p.bitCount >= 1 && p.bitCount <= 8) {     // bits 1-8 are data, LSB first
    p.shift >>= 1;
    if (bit) p.shift |= 0x80;
  }
  p.bitCount++;

  if (p.bitCount == 11) {                       // start + 8 data + parity + stop
    p.received = p.shift;
    p.ready = true;
    p.bitCount = 0;
  }
}

void isrA() { ps2Handle(kbA); }
void isrB() { ps2Handle(kbB); }

// Scan code set 2 -> letter, '\n' for Enter, '\b' for Backspace, 0 otherwise
char scanToChar(uint8_t c) {
  switch (c) {
    case 0x1C: return 'A'; case 0x32: return 'B'; case 0x21: return 'C';
    case 0x23: return 'D'; case 0x24: return 'E'; case 0x2B: return 'F';
    case 0x34: return 'G'; case 0x33: return 'H'; case 0x43: return 'I';
    case 0x3B: return 'J'; case 0x42: return 'K'; case 0x4B: return 'L';
    case 0x3A: return 'M'; case 0x31: return 'N'; case 0x44: return 'O';
    case 0x4D: return 'P'; case 0x15: return 'Q'; case 0x2D: return 'R';
    case 0x1B: return 'S'; case 0x2C: return 'T'; case 0x3C: return 'U';
    case 0x2A: return 'V'; case 0x1D: return 'W'; case 0x22: return 'X';
    case 0x35: return 'Y'; case 0x1A: return 'Z';
    case 0x5A: return '\n';   // Enter
    case 0x66: return '\b';   // Backspace
  }
  return 0;
}

char readKeyboard(PS2Port &p) {
  if (!p.ready) return 0;
  noInterrupts();
  uint8_t code = p.received;
  p.ready = false;
  interrupts();

  if (code == 0xF0) { p.breakNext = true; return 0; }   // next code is a key release
  if (code == 0xE0) return 0;                           // extended-key prefix
  if (p.breakNext) { p.breakNext = false; return 0; }   // ignore the release code
  return scanToChar(code);
}

// ---------- Morse clickers ----------
struct Clicker {
  int pin;
  bool isDown;
  unsigned long lastChange;
  unsigned long pressStart;
  unsigned long releaseTime;
  String symbol;
};

Clicker clickerA = {pinClickerA, false, 0, 0, 0, ""};
Clicker clickerB = {pinClickerB, false, 0, 0, 0, ""};

// Returns a finished letter, '?' for an unrecognised pattern, or 0 if nothing yet
char updateClicker(Clicker &c) {
  unsigned long now = millis();
  bool reading = (digitalRead(c.pin) == HIGH);   // pulldown wiring: HIGH = pressed

  if (reading != c.isDown && (now - c.lastChange) > DEBOUNCE_MS) {
    c.isDown = reading;
    c.lastChange = now;
    if (reading) {
      c.pressStart = now;
    } else {
      c.symbol += ((now - c.pressStart) >= DASH_MS) ? '-' : '.';
      c.releaseTime = now;
    }
  }

  if (!c.isDown && c.symbol.length() > 0 && (now - c.releaseTime) > LETTER_GAP_MS) {
    char letter = decodeMorseSymbol(c.symbol);
    c.symbol = "";
    return letter ? letter : '?';
  }
  return 0;
}

void clearClickers() {
  clickerA.symbol = "";
  clickerB.symbol = "";
}

// ---------- Game state ----------
enum Phase { SENDING, GUESSING, RESULT };
Phase phase = SENDING;
bool aSends = true;               // true: A clicks and B guesses; false: the reverse

char word[MAX_LEN + 1] = "";      // word being sent in Morse
uint8_t wordLen = 0;
char guess[MAX_LEN + 1] = "";     // word being typed by the guesser
uint8_t guessLen = 0;

unsigned long lastLetterTime = 0;
unsigned long resultTime = 0;

void startRound() {
  wordLen = 0;  word[0] = '\0';
  guessLen = 0; guess[0] = '\0';
  clearClickers();
  digitalWrite(pinGreenLED, LOW);
  digitalWrite(pinRedLED, LOW);
  phase = SENDING;
  Serial.print(F("\nPlayer "));
  Serial.print(aSends ? 'A' : 'B');
  Serial.println(F(" is sending. Click a word in Morse."));
}

void setup() {
  Serial.begin(9600);

  pinMode(pinClickerA, INPUT);          // external 10k pulldown
  pinMode(pinClickerB, INPUT);
  pinMode(pinReset, INPUT_PULLUP);      // button to ground

  pinMode(pinGreenLED, OUTPUT);
  pinMode(pinRedLED, OUTPUT);

  pinMode(pinClkA, INPUT_PULLUP);
  pinMode(pinDataA, INPUT_PULLUP);
  pinMode(pinClkB, INPUT_PULLUP);
  pinMode(pinDataB, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(pinClkA), isrA, FALLING);
  attachInterrupt(digitalPinToInterrupt(pinClkB), isrB, FALLING);

  startRound();
}

void loop() {
  // Always read everything so nothing piles up; use only what the phase needs
  char typedA = readKeyboard(kbA);
  char typedB = readKeyboard(kbB);
  char clickA = updateClicker(clickerA);
  char clickB = updateClicker(clickerB);

  Clicker &sender = aSends ? clickerA : clickerB;
  char clicked = aSends ? clickA : clickB;    // letter from the sender's clicker
  char typed   = aSends ? typedB : typedA;    // key from the guesser's keyboard

  if (phase == SENDING) {
    if (clicked == '?') {
      Serial.println(F("\nUnrecognised Morse, try that letter again"));
    } else if (clicked && wordLen < MAX_LEN) {
      word[wordLen++] = clicked;
      word[wordLen] = '\0';
      lastLetterTime = millis();
      Serial.print(F("Letters sent: "));
      Serial.println(wordLen);                // don't reveal the word on screen
    }

    // Word finished: letters received, nothing in progress, long pause
    if (wordLen > 0 && !sender.isDown && sender.symbol.length() == 0 &&
        (millis() - lastLetterTime) > WORD_END_MS) {
      phase = GUESSING;
      Serial.print(F("Word sent ("));
      Serial.print(wordLen);
      Serial.print(F(" letters). Player "));
      Serial.print(aSends ? 'B' : 'A');
      Serial.println(F(": type your guess and press Enter."));
    }
  }
  else if (phase == GUESSING) {
    if (typed == '\n') {
      bool correct = (strcmp(guess, word) == 0);
      digitalWrite(pinGreenLED, correct ? HIGH : LOW);
      digitalWrite(pinRedLED,   correct ? LOW  : HIGH);
      Serial.print(F("Guess: ")); Serial.print(guess);
      Serial.println(correct ? F("  -> CORRECT") : F("  -> WRONG"));
      if (!correct) { Serial.print(F("The word was: ")); Serial.println(word); }
      resultTime = millis();
      phase = RESULT;
    }
    else if (typed == '\b') {
      if (guessLen > 0) guess[--guessLen] = '\0';
      Serial.print(F("Guess so far: ")); Serial.println(guess);
    }
    else if (typed && guessLen < MAX_LEN) {
      guess[guessLen++] = typed;
      guess[guessLen] = '\0';
      Serial.print(F("Guess so far: ")); Serial.println(guess);
    }
  }
  else if (phase == RESULT) {
    if (millis() - resultTime > RESULT_MS) {
      aSends = !aSends;                       // swap roles
      startRound();
    }
  }

  // Reset button: back to the start with A sending
  if (digitalRead(pinReset) == LOW) {
    aSends = true;
    startRound();
    delay(300);                               // crude debounce
  }
}

// paste your decodeMorseSymbol() here
