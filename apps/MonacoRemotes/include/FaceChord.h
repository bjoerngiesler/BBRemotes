#if !defined(FACECHORD_H)
#define FACECHORD_H

//! Tells a single press of a face button (left, right, confirm) from a combination. Confirm together with left or
//! right is one, such as the E-stop (all three): none of the buttons involved then acts as a menu key, until each
//! is released. Left + right without confirm isn't one, so quick scrolling with overlapping presses still works.
class FaceChord {
public:
  enum Key { LEFT = 0, RIGHT = 1, CONFIRM = 2 };

  //! Every cycle, before the presses and releases are handled: which buttons are down now
  void update(bool left, bool right, bool confirm) {
    if(!confirm || !(left || right)) return;
    in_[CONFIRM] = true;
    if(left) in_[LEFT] = true;
    if(right) in_[RIGHT] = true;
  }
  //! The button is down and part of a combination
  bool active(Key k) const { return in_[k]; }
  //! On release: whether the press was part of a combination. The next press starts afresh.
  bool released(Key k) { bool r = in_[k]; in_[k] = false; return r; }

protected:
  bool in_[3] = {false, false, false};
};

#endif // FACECHORD_H
