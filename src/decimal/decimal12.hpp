#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bond {

#ifdef __GNUC__
__extension__ using i128 = __int128;
#else
using i128 = __int128;
#endif

class Decimal12 {
public:
    static constexpr int kDecimals = 12;
    static constexpr i128 kScale = 1000000000000LL; // 10^12

    constexpr Decimal12() noexcept : raw_(0) {}
    constexpr explicit Decimal12(i128 raw_scaled) noexcept : raw_(raw_scaled) {}

    static Decimal12 from_int(int64_t v);
    static Decimal12 parse(std::string_view s);
    static Decimal12 from_double_approx(double v);

    constexpr i128 raw() const noexcept { return raw_; }
    constexpr bool is_zero() const noexcept { return raw_ == 0; }
    constexpr bool is_negative() const noexcept { return raw_ < 0; }
    constexpr bool is_positive() const noexcept { return raw_ > 0; }

    Decimal12 abs() const;
    Decimal12 round(int decimals) const;

    std::string to_string(int decimals = 12, bool trim_trailing_zeros = false) const;
    double to_double() const noexcept;

    Decimal12 operator-() const;
    Decimal12 operator+(const Decimal12& rhs) const;
    Decimal12 operator-(const Decimal12& rhs) const;
    Decimal12 operator*(const Decimal12& rhs) const;
    Decimal12 operator/(const Decimal12& rhs) const;

    Decimal12& operator+=(const Decimal12& rhs);
    Decimal12& operator-=(const Decimal12& rhs);
    Decimal12& operator*=(const Decimal12& rhs);
    Decimal12& operator/=(const Decimal12& rhs);

    constexpr bool operator==(const Decimal12& rhs) const noexcept { return raw_ == rhs.raw_; }
    constexpr bool operator!=(const Decimal12& rhs) const noexcept { return raw_ != rhs.raw_; }
    constexpr bool operator<(const Decimal12& rhs) const noexcept { return raw_ < rhs.raw_; }
    constexpr bool operator<=(const Decimal12& rhs) const noexcept { return raw_ <= rhs.raw_; }
    constexpr bool operator>(const Decimal12& rhs) const noexcept { return raw_ > rhs.raw_; }
    constexpr bool operator>=(const Decimal12& rhs) const noexcept { return raw_ >= rhs.raw_; }

private:
    i128 raw_;
};

} // namespace bond
