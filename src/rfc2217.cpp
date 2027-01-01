#include "rfc2217.h"

#include "config.h"

namespace {
constexpr uint8_t IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240;
constexpr uint8_t OPT_BINARY = 0, OPT_SGA = 3, OPT_COMPORT = 44;
constexpr uint8_t SERVER_OFFSET = 100;

enum : uint8_t {
  SET_BAUDRATE = 1,
  SET_DATASIZE = 2,
  SET_PARITY = 3,
  SET_STOPSIZE = 4,
  SET_CONTROL = 5,
  FLOWCONTROL_SUSPEND = 8,
  FLOWCONTROL_RESUME = 9,
  SET_LINESTATE_MASK = 10,
  SET_MODEMSTATE_MASK = 11,
  PURGE_DATA = 12,
};

// SET_CONTROL values
enum : uint8_t {
  CTL_REQ_DTR = 7, CTL_DTR_ON = 8, CTL_DTR_OFF = 9,
  CTL_REQ_RTS = 10, CTL_RTS_ON = 11, CTL_RTS_OFF = 12,
};

bool supported(uint8_t opt) { return opt == OPT_BINARY || opt == OPT_SGA || opt == OPT_COMPORT; }

uint8_t uartTx[1024];
size_t uartTxLen = 0;
}  // namespace

void Rfc2217Server::begin() {
  Serial1.setRxBufferSize(8192);
  Serial1.begin(baud_, SERIAL_8N1, pins::UART_RX, pins::UART_TX);
  // Open-drain with pull-up, like the stock esp-usb-bridge: never drive the target high.
  pinMode(pins::TGT_RST, OUTPUT_OPEN_DRAIN | PULLUP);
  pinMode(pins::TGT_BOOT, OUTPUT_OPEN_DRAIN | PULLUP);
  releaseTarget();
}

// esptool's reset into the bootloader is
//   DTR=0 RTS=1 (EN low) -> DTR=1 (DTR=1 RTS=1: both released!) -> RTS=0 (IO0 low)
// On a dev board the capacitor on EN keeps the chip in reset through that
// both-released moment, which lasts microseconds over USB. Over Wi-Fi setDTR
// and setRTS arrive as separate packets milliseconds apart, so applying them
// directly let EN rise with IO0 still high: the target booted its app and
// esptool reported "Wrong boot mode". These two delays emulate the capacitor.
// pyserial's rfc2217 client with ?ign_set_control sleeps 100 ms after every
// DTR/RTS change, so the both-released moment lasts 100+ ms: the EN delay must
// be longer than that. Boards with a slow EN RC need IO0 held well past EN.
namespace {
constexpr uint32_t EN_RELEASE_DELAY_MS = 180;  // EN rises this long after it is released
constexpr uint32_t IO0_HOLD_MS = 100;          // IO0 stays low this long after EN rises
}  // namespace

void Rfc2217Server::setEnLow(bool low) {
  enLow_ = low;
  digitalWrite(pins::TGT_RST, low ? LOW : HIGH);
}

void Rfc2217Server::setIo0Low(bool low) {
  io0Low_ = low;
  digitalWrite(pins::TGT_BOOT, low ? LOW : HIGH);
}

void Rfc2217Server::releaseTarget() {
  dtr_ = rts_ = false;
  enReleasePending_ = false;
  io0Hold_ = false;
  setIo0Low(false);
  setEnLow(false);
}

// Same truth table as esp-usb-bridge / ESP dev-board auto-reset circuits:
//   DTR=0 RTS=1 -> EN low (reset)    DTR=1 RTS=0 -> IO0 low (boot select)
// Asserting a line is immediate; releasing EN is delayed (see above).
void Rfc2217Server::applyControlLines() {
  const bool wantEnLow = !dtr_ && rts_;
  const bool wantIo0Low = dtr_ && !rts_;

  if (wantIo0Low) {
    setIo0Low(true);
  } else if (!io0Hold_ && !(io0Low_ && enReleasePending_)) {
    // During a hold, or while EN is still waiting to rise, keep IO0 low:
    // esptool's final DTR=0 can arrive before the delayed EN release, and
    // releasing IO0 then would boot the app. serviceControlLines() releases it.
    setIo0Low(false);
  }

  if (wantEnLow) {
    enReleasePending_ = false;
    setEnLow(true);
  } else if (enLow_ && !enReleasePending_) {
    enReleasePending_ = true;
    enReleaseAt_ = millis() + EN_RELEASE_DELAY_MS;
  }
}

// Called from the serve loop: performs the delayed EN release and IO0 hold.
void Rfc2217Server::serviceControlLines() {
  const uint32_t now = millis();
  if (enReleasePending_ && int32_t(now - enReleaseAt_) >= 0) {
    enReleasePending_ = false;
    setEnLow(false);
    if (io0Low_) {  // chip is sampling IO0 now: keep it low a little longer
      io0Hold_ = true;
      io0HoldUntil_ = now + IO0_HOLD_MS;
    }
  }
  if (io0Hold_ && int32_t(now - io0HoldUntil_) >= 0) {
    io0Hold_ = false;
    setIo0Low(dtr_ && !rts_);
  }
}

void Rfc2217Server::serve(WiFiClient& client) {
  c_ = &client;
  st_ = St::Data;
  sbLen_ = 0;
  paused_ = false;
  memset(weDo_, 0, sizeof(weDo_));
  memset(theyDo_, 0, sizeof(theyDo_));
  client.setNoDelay(true);
  Serial1.updateBaudRate(baud_);              // a replay may have changed it
  while (Serial1.available()) Serial1.read();  // drop stale target output
  recorder_.begin();

  uint8_t buf[1024];
  uint8_t esc[2 * sizeof(buf)];
  bool progLed = false;
  while (client.connected()) {
    bool idle = true;

    // network -> UART (with telnet/RFC2217 parsing)
    int n = client.available();
    if (n > 0) {
      idle = false;
      n = client.read(buf, min<int>(n, sizeof(buf)));
      uartTxLen = 0;
      for (int i = 0; i < n; i++) onNetByte(buf[i]);
      if (uartTxLen) {
        Serial1.write(uartTx, uartTxLen);
        recorder_.host(uartTx, uartTxLen);
        uartTxLen = 0;
      }
    }

    // UART -> network (escape IAC)
    int m = paused_ ? 0 : Serial1.available();
    if (m > 0) {
      idle = false;
      activityLed(true);
      m = Serial1.read(buf, min<int>(m, sizeof(buf)));
      recorder_.target(buf, m);
      size_t k = 0;
      for (int i = 0; i < m; i++) {
        esc[k++] = buf[i];
        if (buf[i] == IAC) esc[k++] = IAC;
      }
      client.write(esc, k);
      activityLed(false);
    }

    // Blue LED fast blink while esptool is writing flash (not for plain serial traffic).
    bool writing = recorder_.progress().writing;
    if (writing != progLed) programmingLed(progLed = writing);

    serviceControlLines();
    if (idle) delay(1);
  }
  if (progLed) programmingLed(false);
  releaseTarget();
  c_ = nullptr;
  recorder_.end();
}

void Rfc2217Server::onNetByte(uint8_t b) {
  switch (st_) {
    case St::Data:
      if (b == IAC) {
        st_ = St::Iac;
      } else if (uartTxLen < sizeof(uartTx)) {
        uartTx[uartTxLen++] = b;
      }
      break;
    case St::Iac:
      if (b == IAC) {
        if (uartTxLen < sizeof(uartTx)) uartTx[uartTxLen++] = IAC;
        st_ = St::Data;
      } else if (b == WILL || b == WONT || b == DO || b == DONT) {
        optCmd_ = b;
        st_ = St::Opt;
      } else if (b == SB) {
        sbLen_ = 0;
        st_ = St::Sb;
      } else {
        st_ = St::Data;  // NOP and friends
      }
      break;
    case St::Opt:
      onOption(optCmd_, b);
      st_ = St::Data;
      break;
    case St::Sb:
      if (b == IAC) {
        st_ = St::SbIac;
      } else if (sbLen_ < sizeof(sb_)) {
        sb_[sbLen_++] = b;
      }
      break;
    case St::SbIac:
      if (b == SE) {
        onSubnegotiation();
        st_ = St::Data;
      } else if (b == IAC) {
        if (sbLen_ < sizeof(sb_)) sb_[sbLen_++] = IAC;
        st_ = St::Sb;
      } else {
        st_ = St::Data;
      }
      break;
  }
}

void Rfc2217Server::onOption(uint8_t cmd, uint8_t opt) {
  uint8_t resp[3] = {IAC, 0, opt};
  if (cmd == WILL) {
    if (!supported(opt)) {
      resp[1] = DONT;
    } else if (!theyDo_[opt]) {
      theyDo_[opt] = true;
      resp[1] = DO;
    } else {
      return;
    }
  } else if (cmd == DO) {
    if (!supported(opt)) {
      resp[1] = WONT;
    } else if (!weDo_[opt]) {
      weDo_[opt] = true;
      resp[1] = WILL;
    } else {
      return;
    }
  } else if (cmd == WONT) {
    theyDo_[opt] = false;
    return;
  } else {  // DONT
    weDo_[opt] = false;
    return;
  }
  sendRaw(resp, sizeof(resp));
}

void Rfc2217Server::onSubnegotiation() {
  if (sbLen_ < 2 || sb_[0] != OPT_COMPORT) return;
  uint8_t cmd = sb_[1];
  const uint8_t* d = sb_ + 2;
  size_t len = sbLen_ - 2;

  switch (cmd) {
    case SET_BAUDRATE: {
      if (len < 4) return;
      uint32_t v = (uint32_t(d[0]) << 24) | (uint32_t(d[1]) << 16) | (uint32_t(d[2]) << 8) | d[3];
      // pyserial re-sends the baud on every timeout change (esptool does that
      // around each command): only touch the UART when it really changes.
      if (v && v != baud_) {
        baud_ = v;
        Serial1.updateBaudRate(baud_);
        Serial.printf("[uart] baud %lu\n", (unsigned long)baud_);
      }
      uint8_t r[4] = {uint8_t(baud_ >> 24), uint8_t(baud_ >> 16), uint8_t(baud_ >> 8), uint8_t(baud_)};
      reply(cmd, r, 4);
      break;
    }
    case SET_DATASIZE:
    case SET_PARITY:
    case SET_STOPSIZE: {
      // Only 8N1 is wired up. Echo the request (pyserial rejects anything else);
      // a query (0) gets the actual setting.
      if (len < 1) return;
      uint8_t v = d[0];
      if (v == 0) v = (cmd == SET_DATASIZE) ? 8 : 1;
      reply(cmd, &v, 1);
      break;
    }
    case SET_CONTROL: {
      if (len < 1) return;
      uint8_t v = d[0];
      switch (v) {
        case CTL_DTR_ON: dtr_ = true; applyControlLines(); break;
        case CTL_DTR_OFF: dtr_ = false; applyControlLines(); break;
        case CTL_RTS_ON: rts_ = true; applyControlLines(); break;
        case CTL_RTS_OFF: rts_ = false; applyControlLines(); break;
        case CTL_REQ_DTR: v = dtr_ ? CTL_DTR_ON : CTL_DTR_OFF; break;
        case CTL_REQ_RTS: v = rts_ ? CTL_RTS_ON : CTL_RTS_OFF; break;
        case 0: v = 1; break;   // query outbound flow control: none
        case 13: v = 14; break; // query inbound flow control: none
        default: break;         // flow control / break settings: accept as-is
      }
      reply(cmd, &v, 1);
      break;
    }
    case PURGE_DATA: {
      if (len < 1) return;
      if (d[0] == 1 || d[0] == 3) {
        while (Serial1.available()) Serial1.read();
      }
      reply(cmd, d, 1);
      break;
    }
    case SET_LINESTATE_MASK:
    case SET_MODEMSTATE_MASK:
      if (len < 1) return;
      reply(cmd, d, 1);
      break;
    case FLOWCONTROL_SUSPEND:
      paused_ = true;
      break;
    case FLOWCONTROL_RESUME:
      paused_ = false;
      break;
    default:
      break;
  }
}

void Rfc2217Server::reply(uint8_t cmd, const uint8_t* data, size_t len) {
  uint8_t out[24];
  size_t k = 0;
  out[k++] = IAC;
  out[k++] = SB;
  out[k++] = OPT_COMPORT;
  out[k++] = cmd + SERVER_OFFSET;
  for (size_t i = 0; i < len && k < sizeof(out) - 3; i++) {
    out[k++] = data[i];
    if (data[i] == IAC) out[k++] = IAC;
  }
  out[k++] = IAC;
  out[k++] = SE;
  sendRaw(out, k);
}

void Rfc2217Server::sendRaw(const uint8_t* data, size_t len) {
  if (c_) c_->write(data, len);
}
