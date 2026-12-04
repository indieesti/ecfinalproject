const int pinClkA = 2;
const int pinDataA = 8;
const int pinClkB = 3;
const int pinDataB = 9;

const int pinClickerA = 4;
const int pinClickerB = 7;

const int pinGreenLED = 5;
const int pinRedLED = 6;

const unsigned long DEBOUNCE_MS   = 30;
const unsigned long DASH_MS       = 250;
const unsigned long LETTER_GAP_MS = 700;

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

// Returns a finished letter, or '\0' if none is ready yet
char updateClicker(Clicker &c) {
  unsigned long now = millis();
  bool reading = (digitalRead(c.pin) == LOW);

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
    return letter;
  }
  return '\0';
}

void setup() {
  Serial.begin(9600);

  pinMode(pinClickerA, INPUT_PULLUP);
  pinMode(pinClickerB, INPUT_PULLUP);

  pinMode(pinGreenLED, OUTPUT);
  pinMode(pinRedLED, OUTPUT);

  // TODO: set pinClkA/B and pinDataA/B once you know their role
}

void loop() {
  char a = updateClicker(clickerA);
  char b = updateClicker(clickerB);

  if (a) { Serial.print("A: "); Serial.println(a); }
  if (b) { Serial.print("B: "); Serial.println(b); }

  // TODO: compare letters to decide match, then:
  // digitalWrite(pinGreenLED, match ? HIGH : LOW);
  // digitalWrite(pinRedLED,   match ? LOW  : HIGH);
}

// paste your decodeMorseSymbol() here
