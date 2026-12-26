#ifndef ALIA_CORE_QUAT_HPP
#define ALIA_CORE_QUAT_HPP

#include <cmath>
#include <concepts>

#include "vec.hpp"

namespace alia {

/// A rotation as a quaternion, with the identity as the default. Angles are in radians and rotations are
/// right-handed, as with transform. Products also follow transform: a * b applies a, then b, which is the
/// Hamilton product of b and a.
/// Rotating needs unit length; call normalized() on the result of long chains of products.
template <std::floating_point T>
struct quat {
    T x = 0, y = 0, z = 0, w = 1;

    constexpr quat() = default;
    constexpr quat(T x, T y, T z, T w) : x(x), y(y), z(z), w(w) {}

    /// Rotation about axis, which need not be normalized but must be nonzero.
    [[nodiscard]] static quat from_axis_angle(vec3<T> axis, T angle_rad) {
        const vec3<T> n = axis.normalized();
        const T s = std::sin(angle_rad / 2);
        return {n.x * s, n.y * s, n.z * s, std::cos(angle_rad / 2)};
    }

    /// The rotation which takes the x, y and z axes to the given ones. They must be orthonormal and
    /// right-handed (x_axis.cross(y_axis) == z_axis).
    [[nodiscard]] static quat from_axes(vec3<T> x_axis, vec3<T> y_axis, vec3<T> z_axis) {
        // Shepperd's method on the matrix with the axes as columns: divide by the largest component
        const T trace = x_axis.x + y_axis.y + z_axis.z;
        if (trace > 0) {
            const T s = std::sqrt(trace + 1) * 2;
            return {(y_axis.z - z_axis.y) / s, (z_axis.x - x_axis.z) / s, (x_axis.y - y_axis.x) / s, s / 4};
        }
        if (x_axis.x > y_axis.y && x_axis.x > z_axis.z) {
            const T s = std::sqrt(1 + x_axis.x - y_axis.y - z_axis.z) * 2;
            return {s / 4, (y_axis.x + x_axis.y) / s, (z_axis.x + x_axis.z) / s, (y_axis.z - z_axis.y) / s};
        }
        if (y_axis.y > z_axis.z) {
            const T s = std::sqrt(1 + y_axis.y - x_axis.x - z_axis.z) * 2;
            return {(y_axis.x + x_axis.y) / s, s / 4, (z_axis.y + y_axis.z) / s, (z_axis.x - x_axis.z) / s};
        }
        const T s = std::sqrt(1 + z_axis.z - x_axis.x - y_axis.y) * 2;
        return {(z_axis.x + x_axis.z) / s, (z_axis.y + y_axis.z) / s, s / 4, (x_axis.y - y_axis.x) / s};
    }

    [[nodiscard]] constexpr vec3<T> apply(vec3<T> v) const {
        const vec3<T> axis{x, y, z};
        const vec3<T> t = axis.cross(v) * T{2};
        return v + t * w + axis.cross(t);
    }

    [[nodiscard]] constexpr vec3<T> operator()(vec3<T> v) const { return apply(v); }

    /// The inverse rotation, for a unit quaternion.
    [[nodiscard]] constexpr quat conjugate() const { return {-x, -y, -z, w}; }

    /// The identity if the length is zero.
    [[nodiscard]] quat normalized() const {
        const T length = std::sqrt(x * x + y * y + z * z + w * w);
        if (length == 0) return {};
        return {x / length, y / length, z / length, w / length};
    }

    [[nodiscard]] friend constexpr quat operator*(const quat& a, const quat& b) {
        return {
            b.w * a.x + a.w * b.x + (b.y * a.z - b.z * a.y),
            b.w * a.y + a.w * b.y + (b.z * a.x - b.x * a.z),
            b.w * a.z + a.w * b.z + (b.x * a.y - b.y * a.x),
            b.w * a.w - (b.x * a.x + b.y * a.y + b.z * a.z)
        };
    }

    constexpr quat& operator*=(const quat& o) { return *this = *this * o; }

    /// Componentwise: q and -q are the same rotation but compare unequal.
    constexpr bool operator==(const quat& other) const = default;
};

using quatf = quat<float>;
using quatd = quat<double>;

} // namespace alia

#endif // ALIA_CORE_QUAT_HPP
