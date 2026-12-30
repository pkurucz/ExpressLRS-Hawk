#include <Arduino.h>
#include <SPI.h>
#include <RadioLib.h>
#include "../../../src/lib/LR2021Driver/LR2021PRAM.h"

Module module(2, 12, 13, 1);

class NopaLR2021 : public LR2021
{
public:
  explicit NopaLR2021(Module *radioModule) : LR2021(radioModule) {}
  int16_t clearRxPayload()
  {
    return module.SPIwriteStream(0x011E, nullptr, 0);
  }
  int16_t clearTxPayload()
  {
    return module.SPIwriteStream(0x011F, nullptr, 0);
  }
  int16_t loadPram(const uint32_t address, const uint32_t *data, const size_t len)
  {
    uint8_t buffer[3 + 12 * sizeof(uint32_t)];
    buffer[0] = address >> 16;
    buffer[1] = address >> 8;
    buffer[2] = address;
    for (size_t i = 0; i < len; i++)
    {
      buffer[3 + i * 4] = data[i] >> 24;
      buffer[4 + i * 4] = data[i] >> 16;
      buffer[5 + i * 4] = data[i] >> 8;
      buffer[6 + i * 4] = data[i];
    }
    return module.SPIwriteStream(
      0x0104, buffer, 3 + len * sizeof(uint32_t));
  }
  int16_t enablePram()
  {
    const uint8_t nop = 0;
    return module.SPIwriteStream(0x012D, &nop, 1);
  }
  int16_t stageReceive()
  {
    RadioModeConfig_t config = {
      .receive = {
        RADIOLIB_LR2021_RX_TIMEOUT_INF,
        0,
        RADIOLIB_IRQ_RX_DEFAULT_FLAGS,
        RADIOLIB_IRQ_RX_DEFAULT_MASK,
        0
      }
    };
    return stageMode(RADIOLIB_RADIO_MODE_RX, &config);
  }
  int16_t launchReceive()
  {
    return launchMode();
  }
  int16_t stageTransmit(const uint8_t *data, const size_t len)
  {
    RadioModeConfig_t config = {
      .transmit = { data, len, 0 }
    };
    return stageMode(RADIOLIB_RADIO_MODE_TX, &config);
  }
  int16_t launchTransmit()
  {
    return launchMode();
  }
};

NopaLR2021 radio(&module);

#ifndef TEST_PACKET_LEN
#define TEST_PACKET_LEN 24
#endif
static constexpr size_t PACKET_LEN = TEST_PACKET_LEN;
static size_t activePacketLen = PACKET_LEN;
#ifdef NOPA_RAW_CRC_CAPTURE
static constexpr size_t RECEIVE_LEN = PACKET_LEN + 3;
#else
static constexpr size_t RECEIVE_LEN = PACKET_LEN;
#endif
static constexpr uint32_t TX_INTERVAL_MS = 100;
static uint32_t sequence = 0;
static uint32_t txOk = 0;
static uint32_t txError = 0;
static uint32_t rxOk = 0;
static uint32_t rxError = 0;
static uint32_t lastTx = 0;
static uint32_t lastReport = 0;
#ifdef NOPA_FEM_DIAG
static bool transmitEnabled = false;
#else
static bool transmitEnabled = true;
#endif
#ifdef NOPA_ROLE_RX
static bool receiveRole = true;
#else
static bool receiveRole = false;
#endif
static bool cwRole = false;
static uint32_t roleStarted = 0;
static int8_t outputPower = 2;
static uint32_t crcPolynomial = 0x005D6DCB;
static uint32_t crcInitial = 0x00FF1D0F;
#if defined(NOPA_CRC_OFF) || defined(NOPA_DEFAULT_CRC)
static bool crcOverrideEnabled = false;
#else
static bool crcOverrideEnabled = true;
#endif

static int16_t applyFlrcCrc()
{
#if defined(NOPA_MODE_FLRC)
  if (!crcOverrideEnabled)
  {
    return RADIOLIB_ERR_NONE;
  }
  const uint8_t crcParams[] = {
    static_cast<uint8_t>(crcPolynomial >> 24),
    static_cast<uint8_t>(crcPolynomial >> 16),
    static_cast<uint8_t>(crcPolynomial >> 8),
    static_cast<uint8_t>(crcPolynomial),
    static_cast<uint8_t>(crcInitial >> 24),
    static_cast<uint8_t>(crcInitial >> 16),
    static_cast<uint8_t>(crcInitial >> 8),
    static_cast<uint8_t>(crcInitial)
  };
  return module.SPIwriteStream(0x0243, crcParams, sizeof(crcParams));
#else
  return RADIOLIB_ERR_NONE;
#endif
}

static int16_t armReceive()
{
  int16_t state = radio.standby();
  if (state == RADIOLIB_ERR_NONE)
  {
    state = radio.clearRxPayload();
  }
  if (state == RADIOLIB_ERR_NONE)
  {
    state = radio.stageReceive();
  }
  if (state == RADIOLIB_ERR_NONE)
  {
    state = applyFlrcCrc();
  }
  if (state == RADIOLIB_ERR_NONE)
  {
    state = radio.launchReceive();
  }
  if (state != RADIOLIB_ERR_NONE)
  {
    Serial.printf("NOPA_RX_START_ERROR state=%d\r\n", state);
  }
  return state;
}

void setup()
{
  Serial.begin(460800);
  delay(500);
  SPI.begin(3, 5, 4, 2);
  radio.irqDioNum = 9;
  radio.tcxoVoltage = VoltageNone;

#ifdef NOPA_TONE_TEST
  static constexpr float TONE_FREQUENCY_MHZ = 2440.0F;
  ConfigFSK_t toneConfig;
  toneConfig.frequency = RADIOLIB_UNIT_MEGA(TONE_FREQUENCY_MHZ);
  toneConfig.bitRate = RADIOLIB_UNIT_KILO(100);
  toneConfig.frequencyDeviation = RADIOLIB_UNIT_KILO(50);
  toneConfig.receiverBandwidth = RADIOLIB_UNIT_KILO(250);
  toneConfig.power = -18;
  toneConfig.preambleLength = 16;
  int16_t state = radio.beginGFSK(toneConfig);
  if (state == RADIOLIB_ERR_NONE)
  {
    state = radio.setRegulatorLDO();
  }
  if (state == RADIOLIB_ERR_NONE)
  {
    state = radio.setOutputPower(-18);
  }
  if (state == RADIOLIB_ERR_NONE)
  {
    state = radio.transmitDirect(
      RADIOLIB_UNIT_MEGA(TONE_FREQUENCY_MHZ));
  }
  Serial.printf("NOPA_CW state=%d frequency=%.6fMHz power=-18dBm\r\n",
    state, TONE_FREQUENCY_MHZ);
  while (true)
  {
    delay(1000);
  }
#else
#if defined(NOPA_MODE_LORA)
  ConfigLoRa_t config;
  config.frequency = RADIOLIB_UNIT_MEGA(2440);
  config.bandwidth = RADIOLIB_UNIT_KILO(812);
  config.spreadingFactor = 6;
  config.codingRate = 8;
  config.power = outputPower;
  config.preambleLength = 14;
  int16_t state = radio.begin(config);
#else
  ConfigFLRC_t config;
  config.frequency = RADIOLIB_UNIT_MEGA(2440);
#ifdef TEST_FLRC_VENDOR
  config.bitRate = RADIOLIB_UNIT_MEGA(2.6);
  config.codingRate = RADIOLIB_FLRC_CR_3_4;
  config.dataShaping = RADIOLIB_SHAPING_0_5;
#else
  config.bitRate = RADIOLIB_UNIT_KILO(650);
  config.codingRate = RADIOLIB_FLRC_CR_1_2;
  config.dataShaping = RADIOLIB_SHAPING_1_0;
#endif
  config.power = outputPower;
  config.preambleLength = 32;
  int16_t state = radio.beginFLRC(config);
#endif

  Serial.printf("NOPA begin state=%d\r\n", state);
#ifndef NOPA_SKIP_PRAM
  if (state == RADIOLIB_ERR_NONE)
  {
    static constexpr size_t PRAM_CHUNK_WORDS = 12;
    for (size_t offset = 0;
         offset < sizeof(pram_lr2021) / sizeof(uint32_t);
         offset += PRAM_CHUNK_WORDS)
    {
      const size_t count = min(
        static_cast<size_t>(PRAM_CHUNK_WORDS),
        sizeof(pram_lr2021) / sizeof(uint32_t) - offset);
      state = radio.loadPram(0x801000 + offset * sizeof(uint32_t),
        pram_lr2021 + offset, count);
      if (state != RADIOLIB_ERR_NONE)
      {
        break;
      }
    }
    if (state == RADIOLIB_ERR_NONE)
    {
      state = radio.enablePram();
    }
    Serial.printf("NOPA PRAM0316 state=%d\r\n", state);
  }
#else
  Serial.println("NOPA PRAM skipped");
#endif

  radio.setRegulatorLDO();
  radio.fixedPacketLengthMode(activePacketLen);

#if defined(NOPA_MODE_LORA)
  state = radio.setFrequency(RADIOLIB_UNIT_MEGA(2440));
  state |= radio.setBandwidth(RADIOLIB_UNIT_KILO(812));
  state |= radio.setSpreadingFactor(6);
  state |= radio.setCodingRate(8, true);
  state |= radio.setPreambleLength(14);
  state |= radio.setSyncWord(0x12);
  state |= radio.setCRC(0);
#else
  state = radio.setFrequency(RADIOLIB_UNIT_MEGA(2440));
#ifdef TEST_FLRC_VENDOR
  state |= radio.setBitRate(RADIOLIB_UNIT_MEGA(2.6));
  state |= radio.setCodingRate(RADIOLIB_FLRC_CR_3_4);
  state |= radio.setDataShaping(RADIOLIB_SHAPING_0_5);
#else
  state |= radio.setBitRate(RADIOLIB_UNIT_KILO(650));
  state |= radio.setCodingRate(RADIOLIB_FLRC_CR_1_2);
  state |= radio.setDataShaping(RADIOLIB_SHAPING_1_0);
#endif
  state |= radio.setPreambleLength(32);
  uint8_t syncWord[] = {0x2D, 0x01, 0x4B, 0x1D};
  state |= radio.setSyncWord(syncWord, sizeof(syncWord));
  state |= radio.setCRC(
#ifdef NOPA_CRC_OFF
    0
#elif defined(NOPA_CRC_LEN_2)
    2
#else
    3
#endif
  );
  state |= applyFlrcCrc();
#endif
  state |= radio.setOutputPower(outputPower);
  Serial.printf("NOPA config state=%d power=%d pins=1,2,3,4,5,12,13\r\n",
    state, outputPower);
  Serial.println("NOPA commands: role=idle|tx|rx|cw; power=dBm; restart. CW limit: 120s.");
#ifdef NOPA_FEM_DIAG
  Serial.println("NOPA_FEM_DIAG: idle at boot; all active roles limited to 120s.");
#endif
#if defined(NOPA_ROLE_RX)
  state = armReceive();
  Serial.printf("NOPA_RX_START state=%d\r\n", state);
#endif
#endif
}

void loop()
{
  if (Serial.available())
  {
    String command = Serial.readStringUntil('\n');
    command.trim();
    if (command == "role=idle" || command == "role=tx" ||
        command == "role=rx" || command == "role=cw")
    {
      transmitEnabled = false;
      receiveRole = false;
      cwRole = false;
      int16_t state = radio.standby();
      if (state == RADIOLIB_ERR_NONE)
      {
        if (command == "role=rx")
        {
          state = armReceive();
          receiveRole = state == RADIOLIB_ERR_NONE;
        }
        else if (command == "role=cw")
        {
          state = radio.transmitDirect(RADIOLIB_UNIT_MEGA(2440));
          cwRole = state == RADIOLIB_ERR_NONE;
        }
        else transmitEnabled = command == "role=tx";
      }
      roleStarted = millis();
      Serial.printf("NOPA_ROLE state=%d command=%s\r\n", state, command.c_str());
    }
    else if (command.startsWith("role="))
    {
      Serial.printf("NOPA_ROLE state=%d command=%s\r\n",
        RADIOLIB_ERR_UNSUPPORTED, command.c_str());
    }
    else if (command.startsWith("power="))
    {
      outputPower = command.substring(6).toInt();
      Serial.printf("NOPA_POWER state=%d value=%d\r\n",
        radio.setOutputPower(outputPower), outputPower);
    }
    else if (command.startsWith("tx_enable="))
    {
      transmitEnabled = command.substring(10).toInt() != 0;
      Serial.printf("NOPA_TX_ENABLE state=0 value=%u\r\n",
        transmitEnabled);
    }
    else if (command.startsWith("crc_override="))
    {
      crcOverrideEnabled = command.substring(13).toInt() != 0;
      Serial.printf("NOPA_CRC_OVERRIDE state=0 value=%u\r\n",
        crcOverrideEnabled);
    }
    else if (command == "restart")
    {
      Serial.println("NOPA_RESTART");
      Serial.flush();
      ESP.restart();
    }
    else if (command.startsWith("crc="))
    {
      const int comma = command.indexOf(',');
      if (comma > 4)
      {
        crcPolynomial = strtoul(command.substring(4, comma).c_str(), nullptr, 16);
        crcInitial = strtoul(command.substring(comma + 1).c_str(), nullptr, 16);
        Serial.printf("NOPA_CRC state=%d poly=%08lX init=%08lX\r\n",
          applyFlrcCrc(), (unsigned long)crcPolynomial,
          (unsigned long)crcInitial);
      }
    }
    else if (command.startsWith("crc_len="))
    {
      const uint8_t crcLength = command.substring(8).toInt();
      Serial.printf("NOPA_CRC_LEN state=%d value=%u\r\n",
        radio.setCRC(crcLength), crcLength);
      if (receiveRole) armReceive();
    }
    else if (command.startsWith("cr="))
    {
      const uint8_t codingRate = command.substring(3).toInt();
      Serial.printf("NOPA_CODING_RATE state=%d value=%u\r\n",
        radio.setCodingRate(codingRate), codingRate);
      if (receiveRole) armReceive();
    }
    else if (command.startsWith("packet_len="))
    {
      const size_t requested = command.substring(11).toInt();
      if ((requested >= 6) && (requested <= 24))
      {
        activePacketLen = requested;
        Serial.printf("NOPA_PACKET_LEN state=%d value=%u\r\n",
          radio.fixedPacketLengthMode(activePacketLen), activePacketLen);
        if (receiveRole) armReceive();
      }
    }
    else if (command.startsWith("bitrate_kbps="))
    {
      const uint32_t bitRate = command.substring(13).toInt() * 1000UL;
      Serial.printf("NOPA_BITRATE state=%d value=%luHz\r\n",
        radio.setBitRate(bitRate), (unsigned long)bitRate);
      if (receiveRole) armReceive();
    }
    else if (command.startsWith("shape="))
    {
      const uint8_t shape = command.substring(6).toInt();
      Serial.printf("NOPA_SHAPE state=%d value=%u\r\n",
        radio.setDataShaping(shape), shape);
      if (receiveRole) armReceive();
    }
  }

  bool deadlineActive = cwRole;
#ifdef NOPA_FEM_DIAG
  deadlineActive = deadlineActive || transmitEnabled || receiveRole;
#endif
  if (deadlineActive && millis() - roleStarted > 120000)
  {
    transmitEnabled = false;
    receiveRole = false;
    cwRole = false;
    Serial.printf("NOPA_DEADLINE_STOP state=%d\r\n", radio.standby());
  }
  if (cwRole) return;
  if (receiveRole)
  {
    if (digitalRead(12))
    {
      const uint32_t irq = radio.getIrqFlags();
      if (irq & RADIOLIB_LR2021_IRQ_RX_DONE)
      {
        uint8_t packet[24] = {0};
        const size_t receivedLength = radio.getPacketLength();
        const float rssi = radio.getRSSI();
        const int16_t state = radio.readData(packet, activePacketLen);
        if (state == RADIOLIB_ERR_NONE)
        {
          rxOk++;
        }
        else
        {
          rxError++;
        }
        Serial.printf("NOPA_RX state=%d irq=%08lX crc=%d len=%u rssi=%.1fdBm data=",
          state, (unsigned long)irq,
          (irq & RADIOLIB_LR2021_IRQ_CRC_ERROR) != 0,
          receivedLength, rssi);
        for (size_t i = 0; i < activePacketLen; i++)
        {
          Serial.printf("%02X", packet[i]);
        }
        Serial.println();
        armReceive();
      }
    }
    if (millis() - lastReport >= 1000)
    {
      lastReport = millis();
      Serial.printf("NOPA_RX_STATS ok=%lu error=%lu\r\n", rxOk, rxError);
    }
    return;
  }

  if (transmitEnabled && millis() - lastTx >= TX_INTERVAL_MS)
  {
    lastTx = millis();
    uint8_t packet[24] = {0};
    const uint32_t currentSequence = sequence++;
    packet[0] = 0xA5;
    packet[1] = currentSequence >> 24;
    packet[2] = currentSequence >> 16;
    packet[3] = currentSequence >> 8;
    packet[4] = currentSequence;
    for (size_t i = 5; i < activePacketLen; i++)
    {
      packet[i] = i ^ currentSequence;
    }

    int16_t state = radio.clearTxPayload();
    if (state == RADIOLIB_ERR_NONE)
    {
      state = radio.stageTransmit(packet, activePacketLen);
    }
    if (state == RADIOLIB_ERR_NONE)
    {
      state = applyFlrcCrc();
    }
    if (state == RADIOLIB_ERR_NONE)
    {
      state = radio.launchTransmit();
    }
    if (state == RADIOLIB_ERR_NONE)
    {
      // finishTransmit enters standby; it does not wait for TX_DONE.
      const uint32_t start = millis();
      while (!digitalRead(12) && millis() - start < 100)
      {
        yield();
      }
      const uint32_t irq = radio.getIrqFlags();
      if (!(irq & RADIOLIB_LR2021_IRQ_TX_DONE) ||
          (irq & RADIOLIB_LR2021_IRQ_TIMEOUT))
      {
        state = RADIOLIB_ERR_TX_TIMEOUT;
        Serial.printf("NOPA_TX_TIMEOUT irq=%08lX\r\n", (unsigned long)irq);
      }
      const int16_t finishState = radio.finishTransmit();
      if (state == RADIOLIB_ERR_NONE)
      {
        state = finishState;
      }
    }
    if (state == RADIOLIB_ERR_NONE)
    {
      txOk++;
    }
    else
    {
      txError++;
      Serial.printf("NOPA_TX_ERROR state=%d\r\n", state);
    }
  }

  if (millis() - lastReport >= 1000)
  {
    lastReport = millis();
    Serial.printf("NOPA_TX ok=%lu error=%lu power=%d\r\n",
      txOk, txError, outputPower);
  }
}
