#if !defined(STICKCENTRE_H)
#define STICKCENTRE_H

//! Centre of one joystick axis, in raw ADC steps. Measured at power-up, then it follows slow drift (low battery,
//! temperature) -- but only while the stick is inside the deadband, where the output is 0 anyway. So a deflected
//! stick is never taken for a new centre, however long it's held (which a high-pass filter would do).
class StickCentre {
public:
  void begin(float raw) { start_ = centre_ = raw; }
  //! Every cycle: reading and deadband (raw steps to either side), time step (s)
  void update(float raw, float deadband, float dt) {
    float diff = raw - centre_;
    if(diff > deadband || diff < -deadband) return;
    if(dt > 0.1f) dt = 0.1f;
    centre_ += diff * dt / TAU;
    if(centre_ > start_ + MAX_SHIFT) centre_ = start_ + MAX_SHIFT;
    if(centre_ < start_ - MAX_SHIFT) centre_ = start_ - MAX_SHIFT;
  }
  float centre() const { return centre_; }

protected:
  static constexpr float TAU = 10.0f;          // s
  static constexpr float MAX_SHIFT = 205.0f;   // 10 % of the half range, from the centre at power-up
  float start_ = 2048, centre_ = 2048;
};

#endif // STICKCENTRE_H
