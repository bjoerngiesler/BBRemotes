#if !defined(BBRUTILS_H)
#define BBRUTILS_H

#include <Arduino.h>
#include <stdarg.h>

namespace bb {
namespace rmt {

// Sigh. That we need to do this every. single. time.
inline int printfFinal(const char* str) {
    Serial.print(str);
    return strlen(str);
}

inline int vprintf(const char* format, va_list args) {
    // The first vsnprintf() consumes the va_list; the second one needs its own copy.
    va_list args2;
    va_copy(args2, args);
    int len = vsnprintf(NULL, 0, format, args);
    if(len < 0) { va_end(args2); return len; }
    char *buf = new char[len+1];
    vsnprintf(buf, len+1, format, args2);
    va_end(args2);
    printfFinal(buf);
    delete[] buf;
    return len; // like printf: number of characters, without the terminating 0
}

// Declared with the format attribute so the compiler checks format strings against their arguments.
inline int printf(const char* format, ...) __attribute__((format(printf, 1, 2)));
inline int printf(const char* format, ...) {
    int retval;
    va_list args;
    va_start(args, format);
    retval = vprintf(format, args);
    va_end(args);
    return retval;
}

//! Enum for unit conversion.
enum Unit {
    UNIT_DEGREES          = 0, // [0..360)
    UNIT_DEGREES_CENTERED = 1, // (-180..180)
    UNIT_UNITY            = 2, // [0..1]
    UNIT_UNITY_CENTERED   = 3, // [-1..1]
    UNIT_RAW              = 4  // dependent on wire interface
};

//! Axis value on the wire (0..maxval) to [0..1]. maxval is odd, so there is no step for the exact centre: a centred
//! stick is sent as the step just below it. That step counts as the centre, otherwise a stick at rest gives -0.001
//! (10 bit) or -0.004 (8 bit) instead of 0, and a droid creeps. Axes with few bits (buttons, battery) have no centre.
inline float rawToNormed(uint32_t raw, uint32_t maxval) {
    if(maxval >= 255 && raw == maxval/2) return 0.5f;
    return float(raw) / float(maxval); // float: axes have at most 16 bits; no double arithmetic on boards without an FPU
}

//! normed goes from 0 to 1, and gets transformed into [0..360], [-180..180], [-1..1] depending on Unit value.
inline float normedToUnit(float normed, Unit unit) {
    normed = constrain(normed, 0.0f, 1.0f);
    switch(unit) {
    case UNIT_DEGREES:
        return normed * 360.0f;
    case UNIT_DEGREES_CENTERED:
        return (normed-0.5f)*360.0f;
    case UNIT_UNITY_CENTERED:
        return (normed-0.5f)*2.0f;
    default:
        break;
    }
    return normed;
}

//! val goes from [0..360], [-180..180], [-1..1] depending on Unit value. Returns value in range [0..1].
inline float unitToNormed(float val, Unit unit) {
    switch(unit) {
    case UNIT_DEGREES:
        val = constrain(val, 0.0f, 360.0f);
        return val / 360.0f;
    case UNIT_DEGREES_CENTERED:
        val = constrain(val, -180.0f, 180.0f);
        return (val / 360.0f) + 0.5f;
    case UNIT_UNITY_CENTERED:
        val = constrain(val, -1.0f, 1.0f);
        return (val / 2.0f) + 0.5f;
    case UNIT_UNITY:
        return constrain(val, 0.0f, 1.0f);
        break;
    default:
        break;
    }
    return val;
}

};
};

#endif // BBRUTILS_H