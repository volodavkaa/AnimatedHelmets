#pragma once
#include "Controller.h"
#include <algorithm>

namespace helmets::elbow {
struct Rotation { float w, x, y, z; };
struct Pose { Rotation rotation; float x, y, z; };
struct Bone { const char* name; bool required, left; };
}

#include "ElbowData.h"

namespace helmets::elbow {
inline float dot(Rotation a, Rotation b) {
    return a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z;
}

inline Rotation unit(Rotation a) {
    const auto s = 1.f / std::sqrt(dot(a,a));
    return {s*a.w, s*a.x, s*a.y, s*a.z};
}

inline Rotation blend(Rotation a, Rotation b, float weight) {
    const float t = dot(a,b) < 0 ? -weight : weight;
    const float u = 1 - weight;
    return unit({a.w*u + b.w*t, a.x*u + b.x*t, a.y*u + b.y*t, a.z*u + b.z*t});
}

inline Pose blend(Pose a, Pose b, float t) {
    return {blend(a.rotation,b.rotation,t),
        a.x+(b.x-a.x)*t, a.y+(b.y-a.y)*t, a.z+(b.z-a.z)*t};
}

using Matrix = float[3][3];
inline void write(Matrix& m, Rotation q) {
    const auto [w,x,y,z] = q;
    m[0][0]=1-2*(y*y+z*z); m[0][1]=2*(x*y-w*z); m[0][2]=2*(x*z+w*y);
    m[1][0]=2*(x*y+w*z); m[1][1]=1-2*(x*x+z*z); m[1][2]=2*(y*z-w*x);
    m[2][0]=2*(x*z-w*y); m[2][1]=2*(y*z+w*x); m[2][2]=1-2*(x*x+y*y);
}

inline Rotation read(const Matrix& m) {
    const auto trace = m[0][0]+m[1][1]+m[2][2];
    if (trace > 0) return unit({1+trace,m[2][1]-m[1][2],m[0][2]-m[2][0],m[1][0]-m[0][1]});
    int i = m[0][0] > m[1][1] ? 0 : 1;
    if (m[2][2] > m[i][i]) i = 2;
    const int j=(i+1)%3, k=(i+2)%3;
    float v[3]{};
    v[i]=1+2*m[i][i]-trace;
    v[j]=m[i][j]+m[j][i];
    v[k]=m[i][k]+m[k][i];
    return unit({m[k][j]-m[j][k],v[0],v[1],v[2]});
}

// Одна опора на поточну позу гри. Після оновлення графа зберігаємо
// новий вихідний поворот для плавного відпускання руки наприкінці жесту.
template<class Ptr, class Mat>
struct DrivenJoint {
    Ptr node, parent;
    Mat baseline{}, last{};
    bool owned{};

    void restore() {
        if (owned && node->parent == parent.get() && node->local.rotate == last)
            node->local.rotate = baseline;
        owned = false;
    }
    void apply(Rotation goal, float weight) {
        if (!weight) return restore();
        auto& live = node->local.rotate;
        if (!owned || live != last) baseline = live;
        const auto q = weight == 1 ? goal : blend(read(baseline.entry),goal,weight);
        write(last.entry,q);
        live = last;
        owned = true;
    }
    bool maintain() {
        if (!owned || node->parent != parent.get()) return false;
        auto& live = node->local.rotate;
        if (live == last) return false;
        baseline = live;
        live = last;
        return true;
    }
};

// Рахуємо окремо проходи рушія й унікальні кроки кліпу. Один крок
// може пройти кілька обчислень скелета до виведення кадру.
struct Coverage {
    unsigned passes{}, covered{}, corrected{}, carryFixes{}, lastChecked{};

    template<class Joints>
    void check(Joints& joints, unsigned sample) {
        if (!sample) return;
        ++passes;
        if (lastChecked!=sample) {
            lastChecked=sample;
            ++covered;
        }
        bool changed=false;
        for (auto& joint : joints)
            if (joint.maintain()) changed=true;
        if (changed) {
            ++corrected;
            if (!joints[0].owned && joints[forearm].owned) ++carryFixes;
        }
    }
};

inline float ramp(double x) {
    const auto t = static_cast<float>(std::clamp(x,0.,1.));
    return t*t*(3-2*t);
}

// На довгій паузі біля ребер керуємо тільки лівою рукою.
inline float weight(double f, bool left) {
    const float fade = ramp((f-1)/12) * ramp((207-f)/12);
    return left ? fade : fade * (ramp((98-f)/16) + ramp((f-106)/14));
}

inline float headWeight(double f) {
    return ramp((40-f)/9) + ramp((f-167)/9);
}

struct Cursor {
    const Clip& clip;
    unsigned i, j;
    float fraction, carry;
    explicit Cursor(const Clip& data, double frame, double fromHold = 0) :
        clip(data), i(static_cast<unsigned>(frame)-1), j(std::min(206u,i+1)),
        fraction(static_cast<float>(frame-1-i)), carry(static_cast<float>(fromHold)) {}

    bool seated() const {
        return clip.frames[i].seated && (fraction == 0 || clip.frames[j].seated);
    }
    Rotation joint(unsigned k) const {
        const auto q = blend(clip.frames[i].joints[k],clip.frames[j].joints[k],fraction);
        return carry ? blend(q,clip.frames[97].joints[k],carry) : q;
    }
    Pose offset(Pose Frame::*member) const {
        const auto p = blend(clip.frames[i].*member,clip.frames[j].*member,fraction);
        return carry ? blend(p,clip.frames[97].*member,carry) : p;
    }
};

// Окремий час кліпу. На повільному кадрі не перескакуємо через контакт.
struct Playback {
    Motion direction{};
    std::uint64_t play{};
    double frame{};

    void begin(Motion m, std::uint64_t sequence) {
        direction=m;
        play=sequence;
        frame=m == Motion::remove ? 1. : 106.;
    }
    Sample advance(const Clip& data, double seconds) {
        if (!std::isfinite(seconds) || seconds < 0 || seconds >= .75)
            return {play,direction,frame,false,true};
        const bool off = direction == Motion::remove;
        const double contact = off ? 29. : 177.;
        const double limit = frame < contact ? contact : (off ? 98. : 207.);
        frame = std::min(limit,frame+30*std::min(seconds,.066));
        return {play,direction,frame,Cursor(data,frame).seated(),false};
    }
};
}
