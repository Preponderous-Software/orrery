// The ship: drive tiers, spooling, mass lock, landing and crashing (and no
// landing on the Sun or the giant planets), moving with a body, steering and
// autopilot. All in drawn km, as the app flies it.
#include <cmath>
#include <vector>

#include "check.hpp"
#include "orrery/flight.hpp"
#include "orrery/system.hpp"

using namespace orrery;

namespace {

constexpr double kDt = 1.0 / 60;
constexpr double kEarthR = 6371;

// The Sun at the origin and an Earth 1 au out along +X.
std::vector<FlightBody> world(Vec3 earthAt = {kAuKm, 0, 0}) {
    std::vector<FlightBody> b(2);
    b[0] = {{0, 0, 0}, 695700, 1e308, true, {}, false, {}, 1};
    b[1] = {earthAt, kEarthR, 25 * kEarthR, true, {}, true, {}, 1};
    return b;
}

void run(Ship& ship, const std::vector<FlightBody>& bodies, double seconds, FlightControls c = {}) {
    for (double t = 0; t < seconds; t += kDt) ship.step(kDt, c, bodies);
}

bool orthonormal(const Ship& s) {
    return std::fabs(length(s.forward) - 1) < 1e-9 && std::fabs(length(s.up) - 1) < 1e-9 &&
           std::fabs(dot(s.forward, s.up)) < 1e-9;
}

}  // namespace

int main() {
    SECTION("tiers climb, and warp 1 is the speed of light");
    for (int i = 1; i < kDriveTierCount; ++i) CHECK(kDriveTiers[i].topKmPerS > kDriveTiers[i - 1].topKmPerS);
    CHECK(kDriveTiers[2].topKmPerS == kLightKmPerS);

    SECTION("the drive spools from rest to warp 3 within a few seconds in empty space");
    {
        Ship ship;
        ship.place({40 * kAuKm, 0, 0}, {0, 1, 0});  // far from everything, heading along an orbit
        ship.setTier(4);
        run(ship, world(), 1.0, {1.0, 0, 0, 0});  // throttle to full in a second
        run(ship, world(), 2.0);
        CHECK_MSG(ship.speed > 0.5 * ship.topSpeed(), std::to_string(ship.speed));
        CHECK(ship.massLock() < 0);
        ship.allStop();
        run(ship, world(), 4.0);
        CHECK_MSG(ship.speed == 0, std::to_string(ship.speed));
    }

    SECTION("mass lock: at warp straight at Earth, the ship slows on its own and lands softly");
    {
        Ship ship;
        const Vec3 earth{kAuKm, 0, 0};
        ship.place(earth - Vec3{0.3 * kAuKm, 0, 0}, {1, 0, 0});
        ship.setTier(3);
        run(ship, world(), 1.0, {1.0, 0, 0, 0});
        bool locked = false, clean = true;
        int k = 0;
        for (; k < 60 * 60 && ship.landed() < 0; ++k) {
            const double before = length(ship.position - earth) - kEarthR;
            ship.step(kDt, {}, world());
            locked = locked || ship.massLock() == 1;
            const double after = length(ship.position - earth) - kEarthR;
            if (before - after > kMassLockPerSecond * before * kDt * 1.0001 + kDriveTiers[0].topKmPerS * kDt) clean = false;
        }
        CHECK(locked && clean);
        CHECK_MSG(k < 60 * 45, std::to_string(k * kDt) + " s");  // the lock's slow final approach takes about half a minute
        CHECK_MSG(ship.landed() == 1 && ship.altitude() > 0, std::to_string(ship.altitude()));
        CHECK_MSG(ship.touchdown().grade == Touchdown::Soft, std::to_string(ship.touchdown().impactKmPerS));
    }

    SECTION("thrusters: slowly onto a surface is a landing, level and at rest; fast into it is a crash");
    {
        const Vec3 earth{kAuKm, 0, 0};
        auto descend = [&](double throttle) {
            Ship ship;
            ship.place(earth - Vec3{kEarthR + 20, 0, 0}, {1, 0, 0});
            ship.setTier(0);
            ship.setThrottle(throttle);
            for (double t = 0; t < 600 && ship.touchdown().grade == Touchdown::None; t += kDt) {
                ship.step(kDt, {}, world());
                CHECK(length(ship.position - earth) >= kEarthR);
            }
            return ship;
        };
        Ship soft = descend(0.03);  // 60 m/s
        CHECK(soft.touchdown().grade == Touchdown::Soft && soft.landed() == 1 && soft.touchdown().body == 1);
        CHECK_MSG(std::fabs(soft.touchdown().impactKmPerS - 0.06) < 0.005, std::to_string(soft.touchdown().impactKmPerS));
        CHECK(soft.speed == 0 && soft.throttle() == 0);
        const Vec3 normal = normalize(soft.position - earth);
        CHECK(std::fabs(dot(soft.forward, normal)) < 1e-9 && dot(soft.up, normal) > 1 - 1e-9 && orthonormal(soft));
        soft.step(kDt, {}, world());
        CHECK(soft.landed() == 1 && soft.touchdown().grade == Touchdown::Soft);  // stays down until it moves

        Ship hard = descend(0.2);  // 400 m/s
        CHECK(hard.touchdown().grade == Touchdown::Hard && hard.landed() == 1);

        Ship crash = descend(1.0);  // 2 km/s
        CHECK_MSG(crash.touchdown().grade == Touchdown::Crash && crash.touchdown().impactKmPerS > kHardLandingKmPerS,
                  std::to_string(crash.touchdown().impactKmPerS));
        CHECK(crash.landed() < 0 && crash.speed == 0 && crash.throttle() == 0);
        CHECK_MSG(std::fabs(crash.altitude() - 0.25 * kEarthR) < 0.01 * kEarthR, std::to_string(crash.altitude()));
        CHECK(dot(crash.forward, normalize(crash.position - earth)) > 1 - 1e-9 && orthonormal(crash));
    }

    SECTION("no solid surface: the Sun and the giant planets cannot be landed on");
    {
        CHECK(!hasSolidSurface(BodyKind::Star, 10));
        for (long giant : {599L, 699L, 799L, 899L}) CHECK(!hasSolidSurface(BodyKind::Planet, giant));
        CHECK(hasSolidSurface(BodyKind::Planet, 399) && hasSolidSurface(BodyKind::Planet, 499));
        CHECK(hasSolidSurface(BodyKind::Moon, 301) && hasSolidSurface(BodyKind::Dwarf, 999));

        // Into the Sun even at a soft-landing speed: lost, put back outside it at rest, pointing out.
        const double sunR = 695700;
        Ship ship;
        ship.place(Vec3{0, -(sunR + 20), 0}, {0, 1, 0});
        ship.setThrottle(0.03);  // 60 m/s
        for (double t = 0; t < 600 && ship.touchdown().grade == Touchdown::None; t += kDt) {
            ship.step(kDt, {}, world());
            CHECK(length(ship.position) >= sunR);
        }
        CHECK_MSG(ship.touchdown().grade == Touchdown::Lost && ship.touchdown().body == 0,
                  std::to_string(ship.touchdown().grade));
        CHECK(ship.landed() < 0 && ship.speed == 0 && ship.throttle() == 0);
        CHECK_MSG(std::fabs(ship.altitude() - 0.25 * sunR) < 0.01 * sunR, std::to_string(ship.altitude()));
        CHECK(dot(ship.forward, normalize(ship.position)) > 1 - 1e-9 && orthonormal(ship));

        // The landing autopilot to Jupiter stops at the standoff instead.
        std::vector<FlightBody> bodies = world();
        const double jupR = 69911;
        const Vec3 jupiter{5.2 * kAuKm, 0, 0};
        bodies.push_back({jupiter, jupR, 25 * jupR, true, {}, false, {}, 1});
        ship.place(jupiter + Vec3{0, 0, 30 * jupR}, {0, 0, 1});
        ship.setTarget(2);
        CHECK(ship.engageLanding(true));
        double t = 0;
        while (ship.autopilot() && t < 120) {
            ship.step(kDt, {}, bodies);
            CHECK(!ship.landing() && ship.touchdown().grade == Touchdown::None);
            t += kDt;
        }
        CHECK_MSG(ship.arrived() == 2 && ship.landed() < 0, std::to_string(t) + " s");
        const double dist = length(ship.position - jupiter);
        CHECK_MSG(std::fabs(dist - Ship::standoff(bodies[2])) < 0.05 * Ship::standoff(bodies[2]), std::to_string(dist));
    }

    SECTION("landed: throttle alone does not move the ship; nose up and throttle lifts off");
    {
        const Vec3 earth{kAuKm, 0, 0};
        Ship ship;
        ship.place(earth - Vec3{kEarthR + 1, 0, 0}, {1, 0, 0});
        ship.setThrottle(0.03);
        run(ship, world(), 60);
        CHECK(ship.landed() == 1);
        const Vec3 at = ship.position;
        ship.setThrottle(1);
        run(ship, world(), 2);
        CHECK(ship.landed() == 1 && ship.speed == 0 && length(ship.position - at) < 1e-9);
        FlightControls up;
        up.pitch = 0.6 / 30;  // 0.6 rad over half a second
        run(ship, world(), 0.5, up);
        run(ship, world(), 2);
        CHECK_MSG(ship.landed() < 0 && ship.speed > 0 && ship.altitude() > 1, std::to_string(ship.altitude()));
        CHECK(ship.touchdown().grade == Touchdown::None && ship.climb() > 0);
    }

    SECTION("landed: the ship turns with its body");
    {
        const Vec3 earth{kAuKm, 0, 0};
        Ship ship;
        ship.place(earth - Vec3{kEarthR + 1, 0, 0}, {1, 0, 0});
        ship.setThrottle(0.03);
        run(ship, world(), 60);
        CHECK(ship.landed() == 1);
        std::vector<FlightBody> spun = world();
        spun[1].frame.x = {0, 1, 0};  // a quarter turn about +Z
        spun[1].frame.y = {-1, 0, 0};
        const Vec3 rel = ship.position - earth, fwd = ship.forward;
        ship.step(kDt, {}, spun);
        CHECK_MSG(length(ship.position - earth - Vec3{-rel.y, rel.x, rel.z}) < 1e-6, std::to_string(ship.position.y));
        CHECK(length(ship.forward - Vec3{-fwd.y, fwd.x, fwd.z}) < 1e-9 && ship.landed() == 1);
    }

    SECTION("landing autopilot: sets down softly on the target, and from a surface climbs out first");
    {
        std::vector<FlightBody> bodies = world();
        const Vec3 earth{kAuKm, 0, 0}, moonAt = earth + Vec3{384400, 0, 0};
        bodies.push_back({moonAt, 1737.4, 12 * 1737.4, true, {}, true, {}, 1});
        Ship ship;
        CHECK(!ship.engageLanding(true));  // no target
        ship.place(earth + Vec3{0, 0, 30 * kEarthR}, {0, 0, 1});
        ship.setTarget(2);
        CHECK(ship.engageLanding(true) && ship.landing());
        double t = 0;
        double lowest = 0;
        while (ship.autopilot() && t < 120) {
            ship.step(kDt, {}, bodies);
            lowest = std::min(lowest, ship.climb());
            t += kDt;
        }
        CHECK_MSG(ship.landed() == 2 && ship.touchdown().grade == Touchdown::Soft,
                  std::to_string(t) + " s, " + std::to_string(ship.touchdown().impactKmPerS) + " km/s");
        CHECK_MSG(t < 60, std::to_string(t) + " s");
        CHECK(lowest < 0);  // it was descending on the way
        CHECK(!ship.engageLanding(true));  // already down on the target

        // Back to Earth: first straight up, out of the Moon's surface.
        ship.setTarget(1);
        CHECK(ship.engageLanding(true));
        const Vec3 normal = normalize(ship.position - moonAt);
        run(ship, bodies, 1.5);
        CHECK(ship.landed() < 0 && ship.altitude() > 0);
        CHECK_MSG(dot(normalize(ship.position - moonAt), normal) > 0.999, std::to_string(dot(normalize(ship.position - moonAt), normal)));
        t = 0;
        while (ship.autopilot() && t < 120) {
            ship.step(kDt, {}, bodies);
            t += kDt;
        }
        CHECK_MSG(ship.landed() == 1 && ship.touchdown().grade == Touchdown::Soft, std::to_string(t) + " s");
    }

    SECTION("inside a body's influence the ship moves with it; outside, it does not");
    {
        Ship near, far;
        const Vec3 earth{kAuKm, 0, 0}, moved = earth + Vec3{0, 30 * 3600, 0};  // an hour of Earth's orbit
        near.place(earth + Vec3{0, 0, 10 * kEarthR}, {0, 1, 0});
        far.place(earth + Vec3{0, 0, 100 * kEarthR}, {0, 1, 0});
        near.step(0, {}, world(earth));
        far.step(0, {}, world(earth));
        CHECK(near.anchor() == 1 && far.anchor() == 0);
        const Vec3 nearBefore = near.position, farBefore = far.position;
        near.step(0, {}, world(moved));
        far.step(0, {}, world(moved));
        CHECK(length(near.position - nearBefore - (moved - earth)) < 1e-6);
        CHECK(length(far.position - farBefore) < 1e-6);
    }

    SECTION("steering keeps the ship's axes orthonormal and turns the right way");
    {
        Ship ship;
        ship.place({40 * kAuKm, 0, 0}, {1, 0, 0});
        for (int k = 0; k < 10000; ++k) ship.step(kDt, {0, 0.013, -0.007, 0.021}, world());
        CHECK(orthonormal(ship));
        ship.place({40 * kAuKm, 0, 0}, {1, 0, 0});
        ship.step(kDt, {0, 0.1, 0, 0}, world());
        CHECK(ship.forward.z > 0);  // pitch up
        ship.place({40 * kAuKm, 0, 0}, {1, 0, 0});
        ship.step(kDt, {0, 0, 0.1, 0}, world());
        CHECK(ship.forward.y < 0);  // yaw right: from +X with +Z up, right is -Y
    }

    SECTION("the controls: tier and throttle clamp, and autopilot needs a present target and yields to the stick");
    {
        Ship ship;
        ship.setTier(-3);
        CHECK(ship.tier() == 0 && ship.topSpeed() == kDriveTiers[0].topKmPerS);
        ship.setTier(99);
        CHECK(ship.tier() == kDriveTierCount - 1 && ship.topSpeed() == kDriveTiers[kDriveTierCount - 1].topKmPerS);
        ship.setThrottle(2);
        CHECK(ship.throttle() == 1);
        ship.setThrottle(-1);
        CHECK(ship.throttle() == -0.25);
        ship.setThrottle(0.5);
        CHECK(ship.throttle() == 0.5);

        // Held throttle keys stop at the same limits.
        std::vector<FlightBody> bodies = world();
        ship.place({0, 3 * kAuKm, 0}, {0, 1, 0});  // deep space
        FlightControls up;
        up.throttleRate = 1;
        run(ship, bodies, 2, up);
        CHECK(ship.throttle() == 1);
        FlightControls down;
        down.throttleRate = -1;
        run(ship, bodies, 2, down);
        CHECK(ship.throttle() == -0.25);

        // Reverse: thrusters at -25% back the ship up at a quarter of their top speed.
        ship.setTier(0);
        run(ship, bodies, 10);
        CHECK_MSG(ship.speed < 0 && std::fabs(ship.speed + 0.25 * ship.topSpeed()) < 0.01, std::to_string(ship.speed));

        ship.allStop();
        CHECK(ship.throttle() == 0 && !ship.autopilot());

        CHECK(!ship.engageAutopilot(true));  // no target
        ship.setTarget(1);
        CHECK(ship.engageAutopilot(true) && ship.autopilot());
        ship.setTarget(-1);
        CHECK(!ship.autopilot());

        // Any stick input takes control back.
        ship.setTarget(1);
        ship.engageAutopilot(true);
        FlightControls stick;
        stick.yaw = 0.01;
        ship.step(kDt, stick, bodies);
        CHECK(!ship.autopilot());

        // A target with no position at this date cannot be flown to.
        bodies[1].present = false;
        ship.engageAutopilot(true);
        ship.step(kDt, {}, bodies);
        CHECK(!ship.autopilot());
    }

    SECTION("autopilot: from 1.5 au away, arrives and stops at the standoff from Mars");
    {
        std::vector<FlightBody> bodies = world();
        const Vec3 mars{-1.5 * kAuKm, 0.2 * kAuKm, 0};
        bodies.push_back({mars, 3390, 25 * 3390, true, {}, true, {}, 1});
        Ship ship;
        ship.place(Vec3{kAuKm, 0, 0} + Vec3{0, 0, 30 * kEarthR}, {0, 0, 1});  // facing away
        ship.setTarget(2);
        CHECK(ship.engageAutopilot(true));
        double t = 0;
        while (ship.autopilot() && t < 120) {
            ship.step(kDt, {}, bodies);
            t += kDt;
        }
        CHECK_MSG(ship.arrived() == 2, std::to_string(t) + " s");
        const double dist = length(ship.position - mars);
        CHECK_MSG(std::fabs(dist - Ship::standoff(bodies[2])) < 0.05 * Ship::standoff(bodies[2]), std::to_string(dist));
        CHECK(ship.speed == 0 && ship.landed() < 0);
        CHECK_MSG(t < 60, std::to_string(t) + " s");
    }

    SECTION("autopilot: steers round a body in the way instead of flying into it, and still arrives");
    {
        // The target is straight behind Earth from the ship; Earth must not be touched.
        for (int landing = 0; landing < 2; ++landing) {
            std::vector<FlightBody> bodies = world();
            const Vec3 mars{1.2 * kAuKm, 0, 0};
            bodies.push_back({mars, 3390, 25 * 3390, true, {}, true, {}, 1});
            Ship ship;
            ship.place(Vec3{0.9 * kAuKm, 0, 0}, {1, 0, 0});  // dead on: Earth is on the line
            ship.setTarget(2);
            CHECK(landing ? ship.engageLanding(true) : ship.engageAutopilot(true));
            double t = 0, closest = 1e308;
            Touchdown::Grade bad = Touchdown::None;
            while (ship.autopilot() && t < 300) {
                ship.step(kDt, {}, bodies);
                t += kDt;
                closest = std::min(closest, length(ship.position - bodies[1].centre) - kEarthR);
                if (ship.touchdown().body == 1) bad = ship.touchdown().grade;
            }
            CHECK_MSG(bad == Touchdown::None && ship.landed() != 1, "touched Earth");
            CHECK_MSG(closest > 0.1 * kEarthR, "passed " + std::to_string(closest) + " km above Earth");
            if (landing) {
                CHECK_MSG(ship.landed() == 2, "landed on " + std::to_string(ship.landed()) + " after " + std::to_string(t) + " s");
            } else {
                CHECK_MSG(ship.arrived() == 2, std::to_string(t) + " s");
            }
        }
        // Nothing in the way: the same straight flight, not a detour.
        std::vector<FlightBody> bodies = world();
        bodies.push_back({{1.2 * kAuKm, 0.3 * kAuKm, 0}, 3390, 25 * 3390, true, {}, true, {}, 1});
        Ship ship;
        ship.place(Vec3{0.9 * kAuKm, 0, 0}, {1, 0, 0});
        ship.setTarget(2);
        ship.engageAutopilot(true);
        const Vec3 start = ship.position;
        run(ship, bodies, 1.0);
        const Vec3 toTarget = normalize(bodies[2].centre - start);
        CHECK_MSG(dot(normalize(ship.position - start), toTarget) > 0.999999, "left the straight line");
    }


    SECTION("orbit hold: flies to the target, then circles it at that distance until told otherwise");
    {
        std::vector<FlightBody> bodies = world();
        const Vec3 mars{-1.5 * kAuKm, 0.2 * kAuKm, 0};
        bodies.push_back({mars, 3390, 25 * 3390, true, {}, true, {}, 1});
        Ship ship;
        ship.place(Vec3{-1.5 * kAuKm + 40 * 3390, 0.2 * kAuKm, 0}, {0, 1, 0});
        CHECK(!ship.engageOrbit(true) && !ship.orbitHold());  // needs a target
        ship.setTarget(2);
        CHECK(ship.engageOrbit(true) && ship.orbitHold() && !ship.orbiting());
        double t = 0;
        while (!ship.orbiting() && t < 120) {
            ship.step(kDt, {}, bodies);
            t += kDt;
        }
        CHECK_MSG(ship.orbiting() && !ship.autopilot(), std::to_string(t) + " s");
        const double r0 = length(ship.position - mars);
        CHECK_MSG(std::fabs(r0 - Ship::standoff(bodies[2])) < 0.05 * Ship::standoff(bodies[2]), std::to_string(r0));
        // One circuit takes 90 s: the distance holds all the way round and the ship comes back.
        const Vec3 start = ship.position - mars;
        double worst = 0, backAt = 1e308;
        for (int i = 0; i < 90 * 60; ++i) {
            ship.step(kDt, {}, bodies);
            worst = std::max(worst, std::fabs(length(ship.position - mars) - r0));
            if (i > 60 && length(ship.position - mars - start) < 0.02 * r0) backAt = std::min(backAt, (i + 1) * kDt);
            CHECK(orthonormal(ship));
        }
        CHECK_MSG(worst < 1e-6 * r0, std::to_string(worst));
        CHECK_MSG(std::fabs(backAt - 90) < 2, std::to_string(backAt));
        CHECK(ship.speed > 0 && ship.landed() < 0 && ship.orbiting());
        // The nose follows the way round: it is level with the planet, not pointing at it.
        CHECK(std::fabs(dot(ship.forward, normalize(ship.position - mars))) < 1e-6);
        // The stick ends it; so does the autopilot, and all stop.
        ship.step(kDt, {0, 0.1, 0, 0}, bodies);
        CHECK(!ship.orbiting() && !ship.orbitHold());
        ship.engageOrbit(true);
        ship.setTarget(2);
        ship.engageAutopilot(true);
        CHECK(!ship.orbitHold());
        ship.engageOrbit(true);
        ship.allStop();
        CHECK(!ship.orbitHold());
        ship.engageOrbit(true);
        ship.setTarget(1);
        CHECK(!ship.orbitHold());
        CHECK(!ship.engageOrbit(false));
    }

    SECTION("the ship is sized to its altitude so it and its camera fit at every scale");
    {
        Ship ship;
        const Vec3 earth{kAuKm, 0, 0};
        ship.place(earth + Vec3{0, 0, kEarthR + 1000}, {0, 1, 0});
        ship.step(0, {}, world());
        CHECK(std::fabs(ship.size() - 10) < 1e-6 && ship.nearest() == 1);
        ship.place(earth + Vec3{0, 0, kEarthR + 0.1}, {0, 1, 0});
        ship.step(0, {}, world());
        CHECK(ship.size() == 0.01);
    }

    return check::finish();
}
