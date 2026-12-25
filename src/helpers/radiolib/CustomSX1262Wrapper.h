#pragma once

#include "CustomSX1262.h"
#include "RadioLibWrappers.h"
#include "SX126xReset.h"

#ifndef USE_SX1262
#define USE_SX1262
#endif

class CustomSX1262Wrapper : public RadioLibWrapper {
  // two-setting hopping: CAD each side in turn, stay and receive where something is heard
  mesh::RadioCfg _cfg[2];
  bool _hop = false, _dwell = false, _held = false, _txing = false;
  uint8_t _cur = 0, _rx_side = 0, _held_side = 0;
  uint32_t _dwell_until = 0, _held_until = 0;

  void tune(uint8_t s) {
    if (s == _cur) return;
    idle();
    setParams(_cfg[s].freq, _cfg[s].bw, _cfg[s].sf, _cfg[s].cr);
    _cur = s;
  }
  bool scanHit() {
    int16_t r = performChannelScan();
    idle();   // also clears the 'CAD done' interrupt flag
    return r == RADIOLIB_LORA_DETECTED;
  }

public:
  bool startHopping(const mesh::RadioCfg& home, const mesh::RadioCfg& other) override {
    _cfg[0] = home;
    _cfg[1] = other;
    _hop = true;
    _dwell = _held = _txing = false;
    _cur = _rx_side = 0;
    idle();
    setParams(home.freq, home.bw, home.sf, home.cr);
    return true;
  }
  void stopHopping() override {
    if (!_hop) return;
    _hop = _dwell = _held = _txing = false;
    _cur = _rx_side = 0;
    idle();
    setParams(_cfg[0].freq, _cfg[0].bw, _cfg[0].sf, _cfg[0].cr);
    wakeFromSleep();   // restart noise floor sampling and receive
  }
  bool isHopping() const override { return _hop; }
  uint8_t getRxSide() const override { return _rx_side; }

  int recvRaw(uint8_t* bytes, int sz) override {
    if (!_hop) return RadioLibWrapper::recvRaw(bytes, sz);
    if (_held && (int32_t)(millis() - _held_until) >= 0) _held = false;
    if (_held) tune(_held_side);
    if (_held || _dwell) {
      int len = RadioLibWrapper::recvRaw(bytes, sz);
      if (len > 0) {
        _rx_side = _cur;
        _dwell = false;
      } else if (_dwell && (int32_t)(millis() - _dwell_until) >= 0 && !isReceivingPacket()) {
        _dwell = false;
      }
      return len;
    }
    tune(_cur ^ 1);
    if (scanHit()) {
      startRecv();
      _dwell = true;
      // about 12 symbols to see a preamble; after that isReceivingPacket() keeps us here
      _dwell_until = millis() + (uint32_t)(12.0f * (1UL << _cfg[_cur].sf) / _cfg[_cur].bw) + 5;
    }
    return 0;
  }

  bool selectTxSide(uint8_t side) override {
    if (_held && side != _held_side) return false;
    _dwell = false;
    tune(side);
    return true;
  }
  bool isTxSideBusy() override { return scanHit(); }
  void holdSide(uint8_t side, uint32_t ms) override {
    if (!_hop) return;
    _held = true;
    _held_side = side;
    _held_until = millis() + ms;
    _dwell = false;
  }

  bool isReceiving() override {
    if (!_hop) return RadioLibWrapper::isReceiving();
    return _dwell || isReceivingPacket();
  }
  bool isInRecvMode() const override { return _hop ? !_txing : RadioLibWrapper::isInRecvMode(); }
  bool startSendRaw(const uint8_t* bytes, int len) override {
    _txing = RadioLibWrapper::startSendRaw(bytes, len);
    return _txing;
  }
  void onSendFinished() override {
    RadioLibWrapper::onSendFinished();
    _txing = false;
  }
  void loop() override {
    if (!_hop) RadioLibWrapper::loop();   // no noise floor sampling across two channels
  }
  void resetAGC() override {
    if (!(_hop && _dwell)) RadioLibWrapper::resetAGC();
  }

  CustomSX1262Wrapper(CustomSX1262& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }

  void setParams(float freq, float bw, uint8_t sf, uint8_t cr) override {
    ((CustomSX1262 *)_radio)->setFrequency(freq);
    ((CustomSX1262 *)_radio)->setSpreadingFactor(sf);
    ((CustomSX1262 *)_radio)->setBandwidth(bw);
    ((CustomSX1262 *)_radio)->setCodingRate(cr);
    updatePreamble(sf);
    PacketMillis pm = calcMaxPacketMillis(sf, bw, cr, preambleLengthForSF(sf));
    ((CustomSX1262 *)_radio)->setPreambleMillis(pm.preambleMillis);
    ((CustomSX1262 *)_radio)->setMaxPayloadMillis(pm.payloadMillis);
  }

  bool isReceivingPacket() override { 
    return ((CustomSX1262 *)_radio)->isReceiving();
  }
  float getCurrentRSSI() override {
    return ((CustomSX1262 *)_radio)->getRSSI(false);
  }
  float getLastRSSI() const override { return ((CustomSX1262 *)_radio)->getRSSI(); }
  float getLastSNR() const override { return ((CustomSX1262 *)_radio)->getSNR(); }

  float packetScore(float snr, int packet_len) override {
    int sf = ((CustomSX1262 *)_radio)->spreadingFactor;
    return packetScoreInt(snr, sf, packet_len);
  }
  uint8_t getSpreadingFactor() const override { return ((CustomSX1262 *)_radio)->spreadingFactor; }
  virtual void powerOff() override {
    ((CustomSX1262 *)_radio)->sleep(false);
  }

  bool setRxBoostedGainMode(bool en) override {
    return ((CustomSX1262 *)_radio)->setRxBoostedGainMode(en) == RADIOLIB_ERR_NONE;
  }
  bool getRxBoostedGainMode() const override {
    return ((CustomSX1262 *)_radio)->getRxBoostedGainMode();
  }

  void doResetAGC() override { sx126xResetAGC((SX126x *)_radio, getRxBoostedGainMode()); }
};
