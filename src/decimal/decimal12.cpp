#include "decimal/decimal12.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace bond {

namespace {

#ifdef __GNUC__
__extension__ using u128 = unsigned __int128;
#else
using u128 = unsigned __int128;
#endif

constexpr u128 kU128Max = ~u128{0};
constexpr u128 kI128MaxAbs = static_cast<u128>(1) << 127; // abs(INT128_MIN)
constexpr u128 kI128MaxPos = kI128MaxAbs - 1;
constexpr u128 kScaleU = static_cast<u128>(Decimal12::kScale);

u128 abs_u128(i128 v) noexcept {
    return v < 0 ? static_cast<u128>(-(v + 1)) + 1 : static_cast<u128>(v);
}

i128 apply_sign(u128 mag, bool negative) {
    if (!negative) {
        if (mag > kI128MaxPos) {
            throw std::overflow_error("Decimal12 positive overflow");
        }
        return static_cast<i128>(mag);
    }
    if (mag == 0) {
        return 0;
    }
    if (mag > kI128MaxAbs) {
        throw std::overflow_error("Decimal12 negative overflow");
    }
    if (mag == kI128MaxAbs) {
        return -static_cast<i128>(kI128MaxPos) - 1;
    }
    return -static_cast<i128>(mag);
}

bool should_round_up_half_even(u128 rem, u128 divisor, u128 quotient) noexcept {
    if (rem == 0) {
        return false;
    }
    u128 other = divisor - rem;
    if (rem > other) {
        return true;
    }
    if (rem < other) {
        return false;
    }
    return (quotient & 1U) != 0U;
}

u128 checked_add_u128(u128 a, u128 b) {
    if (a > kU128Max - b) {
        throw std::overflow_error("Decimal12 intermediate u128 addition overflow");
    }
    return a + b;
}

u128 checked_mul_u128(u128 a, u128 b) {
    if (a == 0 || b == 0) {
        return 0;
    }
    if (a > kU128Max / b) {
        throw std::overflow_error("Decimal12 intermediate u128 multiplication overflow");
    }
    return a * b;
}

} // namespace

Decimal12 Decimal12::from_int(int64_t v) {
    i128 scaled = static_cast<i128>(v) * kScale;
    return Decimal12(scaled);
}

Decimal12 Decimal12::parse(std::string_view s) {
    size_t i = 0;
    size_t n = s.size();
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) {
        ++i;
    }
    while (n > i && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        --n;
    }
    if (i >= n) {
        throw std::invalid_argument("Empty Decimal12 string");
    }

    bool negative = false;
    if (s[i] == '-') {
        negative = true;
        ++i;
    } else if (s[i] == '+') {
        ++i;
    }
    if (i >= n) {
        throw std::invalid_argument("Sign-only Decimal12 string");
    }

    u128 int_part = 0;
    bool saw_digit = false;
    while (i < n && s[i] >= '0' && s[i] <= '9') {
        saw_digit = true;
        u128 digit = static_cast<u128>(s[i] - '0');
        if (int_part > (kU128Max - digit) / 10) {
            throw std::overflow_error("Decimal12 integer part overflow");
        }
        int_part = int_part * 10 + digit;
        ++i;
    }

    u128 frac_part = 0;
    int frac_digits = 0;
    int round_dir = 0; // -1: <0.5, 0: ==0.5, +1: >0.5

    if (i < n && s[i] == '.') {
        ++i;
        while (i < n && s[i] >= '0' && s[i] <= '9') {
            saw_digit = true;
            int d = s[i] - '0';
            if (frac_digits < kDecimals) {
                frac_part = frac_part * 10 + static_cast<u128>(d);
                ++frac_digits;
            } else if (frac_digits == kDecimals) {
                if (d > 5) {
                    round_dir = 1;
                } else if (d < 5) {
                    round_dir = -1;
                } else {
                    round_dir = 0;
                }
                ++frac_digits;
            } else {
                if (round_dir == 0 && d > 0) {
                    round_dir = 1;
                }
            }
            ++i;
        }
    }

    if (!saw_digit || i != n) {
        throw std::invalid_argument("Invalid Decimal12 string: " + std::string(s));
    }

    for (int k = frac_digits; k < kDecimals; ++k) {
        frac_part *= 10;
    }

    u128 total = checked_add_u128(checked_mul_u128(int_part, kScaleU), frac_part);
    if (frac_digits > kDecimals) {
        if (round_dir > 0 || (round_dir == 0 && (total & 1U) != 0U)) {
            total = checked_add_u128(total, 1);
        }
    }

    return Decimal12(apply_sign(total, negative));
}

Decimal12 Decimal12::from_double_approx(double v) {
    if (!std::isfinite(v)) {
        throw std::invalid_argument("Non-finite double in Decimal12::from_double_approx");
    }
    double scaled = std::round(v * static_cast<double>(kScale));
    if (scaled > static_cast<double>(kI128MaxPos) || scaled < -static_cast<double>(kI128MaxPos)) {
        throw std::overflow_error("Decimal12::from_double_approx overflow");
    }
    return Decimal12(static_cast<i128>(scaled));
}

Decimal12 Decimal12::abs() const {
    if (raw_ >= 0) {
        return *this;
    }
    return Decimal12(apply_sign(abs_u128(raw_), false));
}

Decimal12 Decimal12::round(int decimals) const {
    if (decimals < 0 || decimals > kDecimals) {
        throw std::invalid_argument("Decimal12::round decimals must be in [0, 12]");
    }
    if (decimals == kDecimals || raw_ == 0) {
        return *this;
    }
    u128 factor = 1;
    for (int i = 0; i < kDecimals - decimals; ++i) {
        factor *= 10;
    }
    bool neg = raw_ < 0;
    u128 mag = abs_u128(raw_);
    u128 q = mag / factor;
    u128 r = mag % factor;
    if (should_round_up_half_even(r, factor, q)) {
        q += 1;
    }
    u128 rounded = checked_mul_u128(q, factor);
    return Decimal12(apply_sign(rounded, neg));
}

std::string Decimal12::to_string(int decimals, bool trim_trailing_zeros) const {
    if (decimals < 0 || decimals > kDecimals) {
        throw std::invalid_argument("Decimal12::to_string decimals must be in [0, 12]");
    }
    Decimal12 r = (decimals < kDecimals) ? round(decimals) : *this;
    if (r.raw_ == 0) {
        if (decimals == 0 || trim_trailing_zeros) {
            return "0";
        }
        return "0." + std::string(static_cast<size_t>(decimals), '0');
    }

    bool neg = r.raw_ < 0;
    u128 mag = abs_u128(r.raw_);
    u128 int_part = mag / kScaleU;
    u128 frac_part = mag % kScaleU;

    std::string int_str;
    if (int_part == 0) {
        int_str = "0";
    } else {
        while (int_part > 0) {
            int_str.push_back(static_cast<char>('0' + (int_part % 10)));
            int_part /= 10;
        }
        for (size_t l = 0, ri = int_str.size() - 1; l < ri; ++l, --ri) {
            char tmp = int_str[l];
            int_str[l] = int_str[ri];
            int_str[ri] = tmp;
        }
    }

    std::string out;
    if (neg) {
        out.push_back('-');
    }
    out += int_str;

    if (decimals == 0) {
        return out;
    }

    std::string frac_full(kDecimals, '0');
    for (int idx = kDecimals - 1; idx >= 0; --idx) {
        frac_full[static_cast<size_t>(idx)] = static_cast<char>('0' + (frac_part % 10));
        frac_part /= 10;
    }
    std::string frac_sub = frac_full.substr(0, static_cast<size_t>(decimals));
    if (trim_trailing_zeros) {
        while (!frac_sub.empty() && frac_sub.back() == '0') {
            frac_sub.pop_back();
        }
        if (frac_sub.empty()) {
            return out;
        }
    }
    out.push_back('.');
    out += frac_sub;
    return out;
}

double Decimal12::to_double() const noexcept {
    return static_cast<double>(raw_) / static_cast<double>(kScale);
}

Decimal12 Decimal12::operator-() const {
    return Decimal12(apply_sign(abs_u128(raw_), raw_ > 0));
}

Decimal12 Decimal12::operator+(const Decimal12& rhs) const {
    if (rhs.raw_ > 0 && raw_ > std::numeric_limits<i128>::max() - rhs.raw_) {
        throw std::overflow_error("Decimal12 addition overflow");
    }
    if (rhs.raw_ < 0 && raw_ < std::numeric_limits<i128>::min() - rhs.raw_) {
        throw std::overflow_error("Decimal12 addition underflow");
    }
    return Decimal12(raw_ + rhs.raw_);
}

Decimal12 Decimal12::operator-(const Decimal12& rhs) const {
    if (rhs.raw_ < 0 && raw_ > std::numeric_limits<i128>::max() + rhs.raw_) {
        throw std::overflow_error("Decimal12 subtraction overflow");
    }
    if (rhs.raw_ > 0 && raw_ < std::numeric_limits<i128>::min() + rhs.raw_) {
        throw std::overflow_error("Decimal12 subtraction underflow");
    }
    return Decimal12(raw_ - rhs.raw_);
}

Decimal12 Decimal12::operator*(const Decimal12& rhs) const {
    if (raw_ == 0 || rhs.raw_ == 0) {
        return Decimal12(0);
    }
    bool neg = (raw_ < 0) != (rhs.raw_ < 0);
    u128 a = abs_u128(raw_);
    u128 b = abs_u128(rhs.raw_);

    // Fast path when a * b does not overflow u128
    if (a <= kU128Max / b) {
        u128 prod = a * b;
        u128 q = prod / kScaleU;
        u128 r = prod % kScaleU;
        if (should_round_up_half_even(r, kScaleU, q)) {
            q = checked_add_u128(q, 1);
        }
        return Decimal12(apply_sign(q, neg));
    }

    // Split into base 10^12 limbs: a = a_hi * S + a_lo, b = b_hi * S + b_lo
    u128 a_hi = a / kScaleU;
    u128 a_lo = a % kScaleU;
    u128 b_hi = b / kScaleU;
    u128 b_lo = b % kScaleU;

    u128 term_hh = checked_mul_u128(checked_mul_u128(a_hi, b_hi), kScaleU);
    u128 term_hl = checked_mul_u128(a_hi, b_lo);
    u128 term_lh = checked_mul_u128(a_lo, b_hi);
    u128 prod_ll = a_lo * b_lo; // < 10^24, fits in u128
    u128 term_ll = prod_ll / kScaleU;
    u128 rem = prod_ll % kScaleU;

    u128 q = checked_add_u128(term_hh, term_hl);
    q = checked_add_u128(q, term_lh);
    q = checked_add_u128(q, term_ll);

    if (should_round_up_half_even(rem, kScaleU, q)) {
        q = checked_add_u128(q, 1);
    }
    return Decimal12(apply_sign(q, neg));
}

Decimal12 Decimal12::operator/(const Decimal12& rhs) const {
    if (rhs.raw_ == 0) {
        throw std::domain_error("Decimal12 division by zero");
    }
    if (raw_ == 0) {
        return Decimal12(0);
    }
    bool neg = (raw_ < 0) != (rhs.raw_ < 0);
    u128 a = abs_u128(raw_);
    u128 b = abs_u128(rhs.raw_);

    // Fast path when a * S fits in u128
    if (a <= kU128Max / kScaleU) {
        u128 num = a * kScaleU;
        u128 q = num / b;
        u128 r = num % b;
        if (should_round_up_half_even(r, b, q)) {
            q = checked_add_u128(q, 1);
        }
        return Decimal12(apply_sign(q, neg));
    }

    // 256-bit / 128-bit exact division: (a * S) / b
    // Compute 256-bit product (hi, lo) = a * S
    uint64_t a_lo = static_cast<uint64_t>(a);
    uint64_t a_hi = static_cast<uint64_t>(a >> 64);
    u128 p0 = static_cast<u128>(a_lo) * kScaleU;
    u128 p1 = static_cast<u128>(a_hi) * kScaleU;
    u128 lo_low = p0 & 0xFFFFFFFFFFFFFFFFULL;
    u128 mid = (p0 >> 64) + (p1 & 0xFFFFFFFFFFFFFFFFULL);
    u128 lo = lo_low | ((mid & 0xFFFFFFFFFFFFFFFFULL) << 64);
    u128 hi = (p1 >> 64) + (mid >> 64);

    if (hi >= b) {
        throw std::overflow_error("Decimal12 division quotient overflow");
    }

    // Binary long division of 256-bit (hi, lo) by b, knowing quotient < 2^128
    u128 q = 0;
    u128 r = hi;
    for (int bit = 127; bit >= 0; --bit) {
        // Shift r left by 1 and bring down bit of lo
        bool r_top = (r >> 127) != 0;
        r = (r << 1) | ((lo >> bit) & 1U);
        if (r_top || r >= b) {
            r -= b;
            q |= (u128{1} << bit);
        }
    }

    if (should_round_up_half_even(r, b, q)) {
        q = checked_add_u128(q, 1);
    }
    return Decimal12(apply_sign(q, neg));
}

Decimal12& Decimal12::operator+=(const Decimal12& rhs) {
    *this = *this + rhs;
    return *this;
}

Decimal12& Decimal12::operator-=(const Decimal12& rhs) {
    *this = *this - rhs;
    return *this;
}

Decimal12& Decimal12::operator*=(const Decimal12& rhs) {
    *this = *this * rhs;
    return *this;
}

Decimal12& Decimal12::operator/=(const Decimal12& rhs) {
    *this = *this / rhs;
    return *this;
}

} // namespace bond
