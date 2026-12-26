#include "Arduino.h"
#include "Thumby.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/pwm.h"
#include "SPI.h"

static const SPISettings THUMBY_SPI_SETTINGS(4000000, MSBFIRST, SPI_MODE0);

// caller must already hold beginTransaction()
static void sendCommandRaw(uint8_t command){
  digitalWrite(THUMBY_DC_PIN, LOW);
  digitalWrite(THUMBY_CS_PIN, LOW);
  SPI.transfer(command);
  digitalWrite(THUMBY_CS_PIN, HIGH);
}


// Setup pins for link, buttons, and audio
void Thumby::begin(){
  // Setup link pins
  pinMode(THUMBY_LINK_TX_PIN, OUTPUT);
  pinMode(THUMBY_LINK_RX_PIN, INPUT);
  pinMode(THUMBY_LINK_PU_PIN, OUTPUT);
  digitalWrite(THUMBY_LINK_PU_PIN, HIGH);

  // Setup button pins
  pinMode(THUMBY_BTN_LDPAD_PIN, INPUT_PULLUP);
  pinMode(THUMBY_BTN_RDPAD_PIN, INPUT_PULLUP);
  pinMode(THUMBY_BTN_UDPAD_PIN, INPUT_PULLUP);
  pinMode(THUMBY_BTN_DDPAD_PIN, INPUT_PULLUP);
  pinMode(THUMBY_BTN_B_PIN, INPUT_PULLUP);
  pinMode(THUMBY_BTN_A_PIN, INPUT_PULLUP);

  // Set audio pin as pwm
  gpio_set_function(THUMBY_AUDIO_PIN, GPIO_FUNC_PWM);

  // Init half-duplex UART for link cable
  Serial1.setTX(THUMBY_LINK_TX_PIN);
  Serial1.setRX(THUMBY_LINK_RX_PIN);
  Serial1.begin(115200);

  // Setup SPI (explicitly configure SCK/TX before begin)
  SPI.setSCK(THUMBY_SCK_PIN);
  SPI.setTX(THUMBY_SDA_PIN);
  SPI.begin();

  // Reclaim GPIO16 (SPI0's default RX/MISO pin) for software CS *after* SPI.begin()
  pinMode(THUMBY_CS_PIN, OUTPUT);
  digitalWrite(THUMBY_CS_PIN, HIGH);
  pinMode(THUMBY_DC_PIN, OUTPUT);
  digitalWrite(THUMBY_DC_PIN, HIGH);

  // Reset the screen
  pinMode(THUMBY_RESET_PIN, OUTPUT);
  digitalWrite(THUMBY_RESET_PIN, LOW);
  delay(10);
  digitalWrite(THUMBY_RESET_PIN, HIGH);
  delay(10);

  // Init the screen in a single SPI transaction
  SPI.beginTransaction(THUMBY_SPI_SETTINGS);
  sendCommandRaw(SSD1306_DISPLAYOFF);
  sendCommandRaw(SSD1306_SETDISPLAYCLOCKDIV);
  sendCommandRaw(0x80);
  sendCommandRaw(SSD1306_SETDISPLAYOFFSET);
  sendCommandRaw(0x00);
  sendCommandRaw(SSD1306_SETSTARTLINE | 0x00);
  sendCommandRaw(SSD1306_DISPLAYALLON_RESUME);
  sendCommandRaw(SSD1306_NORMALDISPLAY);
  sendCommandRaw(SSD1306_CHARGEPUMP);
  sendCommandRaw(0x14);
  sendCommandRaw(SSD1306_MEMORYMODE);
  sendCommandRaw(0x00);
  sendCommandRaw(SSD1306_SEGREMAP | 1);
  sendCommandRaw(SSD1306_COMSCANDEC);
  sendCommandRaw(SSD1306_SETCONTRAST);
  sendCommandRaw(30);

  sendCommandRaw(SSD1306_SETPRECHARGE);
  sendCommandRaw(0xF1);

  sendCommandRaw(SSD1306_SETVCOMDETECT);
  sendCommandRaw(0x20);

  sendCommandRaw(SSD1306_SETMULTIPLEX);
  sendCommandRaw(40 - 1);

  sendCommandRaw(SSD1306_SETCOMPINS);
  sendCommandRaw(0x12);

  sendCommandRaw(0xAD);
  sendCommandRaw(0x30);

  sendCommandRaw(SSD1306_DISPLAYON);
  SPI.endTransaction();

  // Setup screen buffer
  GraphicsBuffer::begin();
  GraphicsBuffer::setFont(thinPixel7_10ptFontInfo);
}


void Thumby::sendCommand(uint8_t command){
  SPI.beginTransaction(THUMBY_SPI_SETTINGS);
  sendCommandRaw(command);
  SPI.endTransaction();
}


// Send buffer to screen
void Thumby::writeBuffer(uint8_t* buffer, int bufferLength){
  if (buffer == NULL || bufferLength <= 0) return;

  SPI.beginTransaction(THUMBY_SPI_SETTINGS);

  sendCommandRaw(SSD1306_COLUMNADDR);
  sendCommandRaw(28);
  sendCommandRaw(99);

  sendCommandRaw(SSD1306_PAGEADDR);
  sendCommandRaw(0x00);
  sendCommandRaw(0x04);  // 40px / 8 = 5 pages (0..4)

  digitalWrite(THUMBY_DC_PIN, HIGH);
  digitalWrite(THUMBY_CS_PIN, LOW);
  SPI.transfer(buffer, NULL, bufferLength);
  digitalWrite(THUMBY_CS_PIN, HIGH);

  SPI.endTransaction();
}


// Set the screen brightness to a value between 0 (off) and 127 (max)
void Thumby::setBrightness(uint8_t brightness){
  if(brightness > 127){
    brightness = 127;
  }

  SPI.beginTransaction(THUMBY_SPI_SETTINGS);
  sendCommandRaw(SSD1306_SETCONTRAST);
  sendCommandRaw(brightness);
  SPI.endTransaction();
}


// Return true if any buttons in the mask are detected as pressed
bool Thumby::isPressed(uint8_t mask){
  if(mask & (1 << 0) && !digitalRead(THUMBY_BTN_LDPAD_PIN)){
    return true;
  }else if(mask & (1 << 1) && !digitalRead(THUMBY_BTN_RDPAD_PIN)){
    return true;
  }else if(mask & (1 << 2) && !digitalRead(THUMBY_BTN_UDPAD_PIN)){
    return true;
  }else if(mask & (1 << 3) && !digitalRead(THUMBY_BTN_DDPAD_PIN)){
    return true;
  }else if(mask & (1 << 4) && !digitalRead(THUMBY_BTN_B_PIN)){
    return true;
  }else if(mask & (1 << 5) && !digitalRead(THUMBY_BTN_A_PIN)){
    return true;
  }

  return false;
}


// Pack dataBuf into packedBuf (adds 2 size bytes, 1 checksum).
// Returns packed length, or -1 if size is invalid / doesn't fit.
int16_t Thumby::linkPack(uint8_t* dataBuf, uint16_t dataBufLen, uint8_t* packedBuf, uint16_t packedBufLen){
  if(dataBuf == NULL || packedBuf == NULL) return -1;

  uint16_t packetLength = dataBufLen + 3;
  if(dataBufLen > 512 || packetLength > packedBufLen){
    return -1;
  }

  packedBuf[0] = (dataBufLen >> 8) & 0xff;
  packedBuf[1] = dataBufLen & 0xff;
  packedBuf[2] = 0;

  for(uint16_t b = 0; b < dataBufLen; b++){
    packedBuf[2] ^= dataBuf[b];
    packedBuf[b + 3] = dataBuf[b];
  }

  return (int16_t)packetLength;
}


// Unpack packedBuf to dataBuf (strips 2 size bytes and 1 checksum).
// Returns data length, or -1 on size/checksum failure.
int16_t Thumby::linkUnpack(uint8_t* packedBuf, uint16_t packedBufLen, uint8_t* dataBuf, uint16_t dataBufLen){
  if(packedBuf == NULL || dataBuf == NULL || packedBufLen < 3) return -1;

  uint16_t dataLength = ((uint16_t)packedBuf[0] << 8) | packedBuf[1];
  uint16_t payloadLen = packedBufLen - 3;

  if(payloadLen > dataBufLen || dataLength != payloadLen){
    return -1;
  }

  uint8_t checksum = 0;
  for(uint16_t b = 0; b < dataLength; b++){
    dataBuf[b] = packedBuf[b + 3];
    checksum ^= dataBuf[b];
  }

  if(checksum != packedBuf[2]){
    return -1;
  }

  return (int16_t)dataLength;
}


// Start playing a sound through the buzzer using pwm (does not block)
void Thumby::play(uint32_t freq, uint16_t duty){
  if(freq == 0){
    stopPlay();
    return;
  }

  uint32_t sysHz = clock_get_hz(clk_sys);
  if(freq > sysHz) return;

  float clkdiv = 1.0f;
  uint32_t wrap = sysHz / freq - 1;
  if(wrap > 65535){
    clkdiv = (float)sysHz / (65536.0f * (float)freq);
    if(clkdiv > 255.0f) clkdiv = 255.0f;
    wrap = (uint32_t)((float)sysHz / (clkdiv * (float)freq)) - 1;
    if(wrap > 65535) wrap = 65535;
  }

  uint32_t level = (uint32_t)(wrap * (duty / 65535.0f));
  uint8_t slice_num = pwm_gpio_to_slice_num(THUMBY_AUDIO_PIN);
  uint8_t chan = pwm_gpio_to_channel(THUMBY_AUDIO_PIN);

  pwm_set_clkdiv(slice_num, clkdiv);
  pwm_set_wrap(slice_num, (uint16_t)wrap);
  pwm_set_chan_level(slice_num, chan, (uint16_t)level);
  pwm_set_enabled(slice_num, true);
}


// Turn off sound that's currently playing on pwm
void Thumby::stopPlay(){
  uint8_t slice_num = pwm_gpio_to_slice_num(THUMBY_AUDIO_PIN);
  pwm_set_enabled(slice_num, false);
}