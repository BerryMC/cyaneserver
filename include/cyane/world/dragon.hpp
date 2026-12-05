#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "cyane/world/noise.hpp"

namespace cyane::world::dragon {

// PhaseList 序号（DataWatcher PHASE 的值，客户端据此渲染各部件动画）
enum class Phase : std::int32_t {
    holding_pattern = 0,
    strafe_player = 1,
    landing_approach = 2,
    landing = 3,
    takeoff = 4,
    sitting_flaming = 5,
    sitting_scanning = 6,
    sitting_attacking = 7,
    charging_player = 8,
    dying = 9,
    hover = 10,
};

inline constexpr std::int32_t kPhaseCount = 11;

// 末地中央基座（我们生成器固定放在 (0,64,0)，对应 WorldGenEndPodium.END_PODIUM_LOCATION）
inline constexpr std::int32_t kPodiumX = 0;
inline constexpr std::int32_t kPodiumY = 64;
inline constexpr std::int32_t kPodiumZ = 0;

inline constexpr float kMaxHealth = 200.0f;
inline constexpr std::int32_t kDeathTicks = 200;

// PhaseSittingBase / PhaseHover：静止阶段（受击不进入 DYING，受伤累积到 25% 才起飞）
[[nodiscard]] constexpr bool is_stationary(Phase p) noexcept {
    return p == Phase::sitting_flaming || p == Phase::sitting_scanning ||
           p == Phase::sitting_attacking || p == Phase::hover;
}

// PhaseBase.getMaxRiseOrFall（各子类覆盖值）
[[nodiscard]] constexpr float max_rise_or_fall(Phase p) noexcept {
    switch (p) {
        case Phase::landing:
        case Phase::charging_player:
        case Phase::dying:
            return p == Phase::landing ? 1.5f : 3.0f;
        case Phase::hover:
            return 1.0f;
        default:
            return 0.6f;
    }
}

[[nodiscard]] constexpr double wrap_degrees(double value) noexcept {
    double v = std::fmod(value, 360.0);
    if (v >= 180.0) {
        v -= 360.0;
    } else if (v < -180.0) {
        v += 360.0;
    }
    return v;
}

// MathHelper.clamp：NaN 原样透传（两个比较都为假）
[[nodiscard]] constexpr double clamp_double(double value, double lo, double hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

// EntityDragon.PathPoint
struct PathPoint {
    double x{0.0};
    double y{0.0};
    double z{0.0};
    bool visited{false};
    float distance_to_target{0.0f};
    float total_path_distance{0.0f};
    float distance_to_next{0.0f};
    int previous{-1};
    int index{-1};

    [[nodiscard]] bool is_assigned() const noexcept { return index >= 0; }
    [[nodiscard]] float distance_to(const PathPoint& o) const noexcept {
        const auto dx = static_cast<float>(x - o.x);
        const auto dy = static_cast<float>(y - o.y);
        const auto dz = static_cast<float>(z - o.z);
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    [[nodiscard]] float distance_to_squared(const PathPoint& o) const noexcept {
        const auto dx = static_cast<float>(x - o.x);
        const auto dy = static_cast<float>(y - o.y);
        const auto dz = static_cast<float>(z - o.z);
        return dx * dx + dy * dy + dz * dz;
    }
};

// EntityDragon.neighbors：每个路径点的邻接位图（bit i = 与 pathPoints[i] 相邻）
inline constexpr std::array<std::int32_t, 24> kNeighbors{
    6146,    8197,    8202,    16404,   32808,   32848,    65696,    131392,
    131712,  263424,  526848,  525313,  1581057, 3166214,  2138120,  6373424,
    4358208, 12910976, 9044480, 9706496, 15216640, 13688832, 11763712, 8257536};

// PathHeap：按 distanceToTarget 排序的二叉堆（存路径点下标）
class PathHeap {
public:
    void clear() { heap_.clear(); }
    [[nodiscard]] bool empty() const noexcept { return heap_.empty(); }

    void add(const std::array<PathPoint, 24>& pts, int idx) {
        heap_.push_back(idx);
        sift_up(pts, heap_.size() - 1);
    }

    [[nodiscard]] int dequeue(const std::array<PathPoint, 24>& pts) {
        const int top = heap_.front();
        heap_.front() = heap_.back();
        heap_.pop_back();
        if (!heap_.empty()) {
            sift_down(pts, 0);
        }
        return top;
    }

    void change_distance(const std::array<PathPoint, 24>& pts, int idx) {
        for (std::size_t i = 0; i < heap_.size(); ++i) {
            if (heap_[i] == idx) {
                sift_up(pts, i);
                return;
            }
        }
    }

private:
    [[nodiscard]] static bool less(const std::array<PathPoint, 24>& pts, int a, int b) noexcept {
        return pts[static_cast<std::size_t>(a)].distance_to_target <
               pts[static_cast<std::size_t>(b)].distance_to_target;
    }
    void sift_up(const std::array<PathPoint, 24>& pts, std::size_t i) {
        while (i > 0) {
            const std::size_t parent = (i - 1) / 2;
            if (!less(pts, heap_[i], heap_[parent])) {
                break;
            }
            std::swap(heap_[i], heap_[parent]);
            i = parent;
        }
    }
    void sift_down(const std::array<PathPoint, 24>& pts, std::size_t i) {
        const std::size_t n = heap_.size();
        while (true) {
            const std::size_t left = i * 2 + 1;
            const std::size_t right = left + 1;
            std::size_t smallest = i;
            if (left < n && less(pts, heap_[left], heap_[smallest])) {
                smallest = left;
            }
            if (right < n && less(pts, heap_[right], heap_[smallest])) {
                smallest = right;
            }
            if (smallest == i) {
                break;
            }
            std::swap(heap_[i], heap_[smallest]);
            i = smallest;
        }
    }

    std::vector<int> heap_;
};

// 路径（节点下标序列 + 当前游标，对应 Path / PathEntity）
struct DragonPath {
    std::vector<int> nodes;
    std::size_t index{0};

    [[nodiscard]] bool valid() const noexcept { return !nodes.empty(); }
    [[nodiscard]] bool finished() const noexcept { return !valid() || index >= nodes.size(); }
    void increment_index() noexcept {
        if (index < nodes.size()) {
            ++index;
        }
    }
    [[nodiscard]] const PathPoint* current(const std::array<PathPoint, 24>& pts) const noexcept {
        return finished() ? nullptr : &pts[static_cast<std::size_t>(nodes[index])];
    }
};

// 各阶段自己的运行时状态（原版每个 Phase 对象各持一份，这里合并成一个结构）
struct PhaseState {
    // HOLDING_PATTERN / STRAFE_PLAYER / LANDING_APPROACH / TAKEOFF
    DragonPath current_path;
    bool has_target_location{false};
    double target_x{0.0};
    double target_y{0.0};
    double target_z{0.0};
    bool clockwise{false};                   // PhaseHoldingPattern
    bool holding_pattern_clockwise{false};   // PhaseStrafePlayer
    // STRAFE_PLAYER
    int fireball_charge{0};
    bool has_attack_target{false};
    std::uint32_t attack_target{0};
    double attack_target_x{0.0};
    double attack_target_y{0.0};
    double attack_target_z{0.0};
    // SITTING_SCANNING
    int scanning_time{0};
    // SITTING_ATTACKING
    int attacking_ticks{0};
    // SITTING_FLAMING
    int flame_ticks{0};
    int flame_count{0};
    // CHARGING_PLAYER
    int time_since_charge{0};
    // DYING
    int time{0};
    // TAKEOFF
    bool first_tick{true};
};

struct Dragon {
    double x{0.0};
    double y{0.0};
    double z{0.0};
    double motion_x{0.0};
    double motion_y{0.0};
    double motion_z{0.0};
    float yaw{0.0f};
    float pitch{0.0f};
    float random_yaw_velocity{0.0f};
    float health{kMaxHealth};
    bool slowed{false};
    bool collided_horizontally{false};
    bool collided_vertically{false};
    int death_ticks{0};
    int growl_time{100};
    int sitting_damage_received{0};
    float anim_time{0.0f};
    float prev_anim_time{0.0f};
    int ring_buffer_index{-1};
    std::array<std::array<double, 3>, 64> ring_buffer{};

    Phase phase{Phase::hover};
    // 当前治疗中的水晶（0 = 无）
    std::uint32_t healing_crystal{0};
    std::int32_t ticks_existed{0};
    PhaseState state{};
    std::array<PathPoint, 24> path_points{};
    bool path_points_ready{false};
};

// EntityDragon.initPathPoints：三圈共 24 个盘旋点（12 + 8 + 4），
// 高度取 max(海平面+10, 地表+j)
using GroundHeightFn = std::function<std::int32_t(std::int32_t, std::int32_t)>;

inline void init_path_points(Dragon& d, std::int32_t sea_level, const GroundHeightFn& ground) {
    if (d.path_points_ready) {
        return;
    }
    constexpr double kPi = 3.14159265358979323846;
    for (int i = 0; i < 24; ++i) {
        int j = 5;
        double l = 0.0;
        double i1 = 0.0;
        // 原版是 float 运算（60.0F * MathHelper.cos(2.0F * (...))），这里保持 float
        if (i < 12) {
            const float a = 2.0f * (-static_cast<float>(kPi) + 0.2617994f * static_cast<float>(i));
            l = static_cast<double>(static_cast<int>(60.0f * std::cos(a)));
            i1 = static_cast<double>(static_cast<int>(60.0f * std::sin(a)));
        } else if (i < 20) {
            const float a = 2.0f * (-static_cast<float>(kPi) +
                                    0.3926991f * static_cast<float>(i - 12));
            l = static_cast<double>(static_cast<int>(40.0f * std::cos(a)));
            i1 = static_cast<double>(static_cast<int>(40.0f * std::sin(a)));
            j += 10;
        } else {
            const float a = 2.0f * (-static_cast<float>(kPi) +
                                    (static_cast<float>(kPi) / 4.0f) * static_cast<float>(i - 20));
            l = static_cast<double>(static_cast<int>(20.0f * std::cos(a)));
            i1 = static_cast<double>(static_cast<int>(20.0f * std::sin(a)));
        }
        const auto bx = static_cast<std::int32_t>(l);
        const auto bz = static_cast<std::int32_t>(i1);
        const int top = ground(bx, bz);
        const int y = std::max(sea_level + 10, top + j);
        auto& p = d.path_points[static_cast<std::size_t>(i)];
        p.x = l;
        p.y = static_cast<double>(y);
        p.z = i1;
        p.visited = false;
        p.distance_to_target = 0.0f;
        p.total_path_distance = 0.0f;
        p.distance_to_next = 0.0f;
        p.previous = -1;
        p.index = -1;
    }
    d.path_points_ready = true;
}

// EntityDragon.getNearestPpIdx：最近的路径点下标。
// 水晶全灭（alive_crystals == 0）时从 12 起找——只在外圈盘旋，不回中央
[[nodiscard]] inline int nearest_path_point_index(const Dragon& d, double x, double y, double z,
                                                  int alive_crystals) noexcept {
    float best = 10000.0f;
    int best_idx = 0;
    PathPoint probe;
    probe.x = std::floor(x);
    probe.y = std::floor(y);
    probe.z = std::floor(z);
    const int start = alive_crystals == 0 ? 12 : 0;
    for (int k = start; k < 24; ++k) {
        const auto& p = d.path_points[static_cast<std::size_t>(k)];
        const float dist = p.distance_to_squared(probe);
        if (dist < best) {
            best = dist;
            best_idx = k;
        }
    }
    return best_idx;
}

// EntityDragon.makePath：沿 previous 回溯成节点序列（起点在前）
[[nodiscard]] inline DragonPath make_path(const std::array<PathPoint, 24>& pts, int start,
                                          int finish) {
    DragonPath out;
    std::vector<int> reversed;
    for (int cur = finish; cur >= 0; cur = pts[static_cast<std::size_t>(cur)].previous) {
        reversed.push_back(cur);
        if (cur == start) {
            break;
        }
    }
    out.nodes.assign(reversed.rbegin(), reversed.rend());
    out.index = 0;
    return out;
}

// EntityDragon.findPath：A*，失败时退到"离终点最近的已访问点"
[[nodiscard]] inline std::optional<DragonPath> find_path(Dragon& d, int start_idx, int finish_idx,
                                                         std::optional<int> and_then,
                                                         int alive_crystals) {
    auto& pts = d.path_points;
    for (auto& p : pts) {
        p.visited = false;
        p.distance_to_target = 0.0f;
        p.total_path_distance = 0.0f;
        p.distance_to_next = 0.0f;
        p.previous = -1;
        p.index = -1;
    }
    PathHeap queue;
    auto& start = pts[static_cast<std::size_t>(start_idx)];
    auto& finish = pts[static_cast<std::size_t>(finish_idx)];
    start.total_path_distance = 0.0f;
    start.distance_to_next = start.distance_to(finish);
    start.distance_to_target = start.distance_to_next;
    start.index = 0;
    queue.clear();
    queue.add(pts, start_idx);
    int nearest = start_idx;
    int counter = 0;
    const int lower_bound = alive_crystals == 0 ? 12 : 0;

    while (!queue.empty()) {
        const int current_idx = queue.dequeue(pts);
        auto& current = pts[static_cast<std::size_t>(current_idx)];
        if (current_idx == finish_idx) {
            if (and_then) {
                pts[static_cast<std::size_t>(*and_then)].previous = finish_idx;
                return make_path(pts, start_idx, *and_then);
            }
            return make_path(pts, start_idx, finish_idx);
        }
        if (current.distance_to(finish) < pts[static_cast<std::size_t>(nearest)].distance_to(finish)) {
            nearest = current_idx;
        }
        current.visited = true;
        for (int i1 = lower_bound; i1 < 24; ++i1) {
            if ((kNeighbors[static_cast<std::size_t>(current_idx)] & (1 << i1)) == 0) {
                continue;
            }
            auto& next = pts[static_cast<std::size_t>(i1)];
            if (next.visited) {
                continue;
            }
            const float total = current.total_path_distance + current.distance_to(next);
            if (!next.is_assigned() || total < next.total_path_distance) {
                next.previous = current_idx;
                next.total_path_distance = total;
                next.distance_to_next = next.distance_to(finish);
                next.index = ++counter;
                if (next.distance_to_target == 0.0f) {
                    next.distance_to_target = next.total_path_distance + next.distance_to_next;
                    queue.add(pts, i1);
                } else {
                    next.distance_to_target = next.total_path_distance + next.distance_to_next;
                    queue.change_distance(pts, i1);
                }
            }
        }
    }
    if (nearest == start_idx) {
        return std::nullopt;
    }
    if (and_then) {
        pts[static_cast<std::size_t>(*and_then)].previous = nearest;
        return make_path(pts, start_idx, *and_then);
    }
    return make_path(pts, start_idx, nearest);
}

// navigateToNextPathNode：取当前节点并叠加 [0,20) 的随机抬高
inline void navigate_to_next_path_node(Dragon& d, gen::JavaRandom& rand) {
    auto& st = d.state;
    if (!st.current_path.valid() || st.current_path.finished()) {
        return;
    }
    const auto* node = st.current_path.current(d.path_points);
    if (node == nullptr) {
        return;
    }
    const double nx = node->x;
    const double nz = node->z;
    const double ny = node->y;
    st.current_path.increment_index();
    double raised = ny;
    // 原版的 do-while：nextFloat() * 20 < 0 时重掷（nextFloat 恒 >= 0，实际只掷一次）
    do {
        raised = ny + static_cast<double>(rand.next_float() * 20.0f);
    } while (raised < ny);
    st.has_target_location = true;
    st.target_x = nx;
    st.target_y = raised;
    st.target_z = nz;
}

// PhaseManager.setPhase：切阶段时保留状态但重置本阶段的计时器
inline void set_phase(Dragon& d, Phase next) noexcept {
    d.phase = next;
    auto& st = d.state;
    switch (next) {
        case Phase::holding_pattern:
        case Phase::landing_approach:
        case Phase::strafe_player:
        case Phase::takeoff:
            st.current_path = DragonPath{};
            st.has_target_location = false;
            break;
        case Phase::landing:
            st.has_target_location = false;
            break;
        case Phase::sitting_scanning:
            st.scanning_time = 0;
            break;
        case Phase::sitting_attacking:
            st.attacking_ticks = 0;
            break;
        case Phase::sitting_flaming:
            st.flame_ticks = 0;
            ++st.flame_count;
            break;
        case Phase::charging_player:
            st.has_target_location = false;
            st.time_since_charge = 0;
            break;
        case Phase::dying:
            st.has_target_location = false;
            st.time = 0;
            break;
        case Phase::hover:
            st.has_target_location = false;
            break;
    }
    if (next == Phase::takeoff) {
        st.first_tick = true;
    }
    if (next == Phase::strafe_player) {
        st.fireball_charge = 0;
        st.has_attack_target = false;
    }
}

// 玩家快照（与 net::PlayerSnapshot 的最小公共子集，避免 dragon.hpp 依赖 net）
struct PlayerRef {
    std::uint32_t entity_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    bool spectator{false};
};

// 阶段本地更新产生的事件（由 Server 落地成封包/伤害）
struct DragonEvents {
    bool fireball{false};          // STRAFE_PLAYER 喷出龙息弹
    double fireball_x{0.0};
    double fireball_y{0.0};
    double fireball_z{0.0};
    double fireball_dx{0.0};
    double fireball_dy{0.0};
    double fireball_dz{0.0};
    bool flame_cloud{false};       // SITTING_FLAMING 第 10 tick 生成龙息云
    double cloud_x{0.0};
    double cloud_y{0.0};
    double cloud_z{0.0};
    bool growl{false};             // 咆哮音效
};

// getYawFactor：PhaseBase 0.7/f1/f；PhaseLanding f1/f
[[nodiscard]] inline float yaw_factor(const Dragon& d) noexcept {
    const auto speed =
        static_cast<float>(std::sqrt(d.motion_x * d.motion_x + d.motion_z * d.motion_z)) + 1.0f;
    const float capped = std::min(speed, 40.0f);
    if (d.phase == Phase::landing) {
        return capped / speed;
    }
    return 0.7f / capped / speed;
}

// PhaseBase.doLocalUpdate 的分派
inline void update_phase(Dragon& d, gen::JavaRandom& rand, int alive_crystals,
                         std::int32_t sea_level, const GroundHeightFn& ground,
                         const std::vector<PlayerRef>& players, DragonEvents& events) {
    auto& st = d.state;
    const auto nearest_player = [&](double cx, double cz, double range) -> const PlayerRef* {
        const PlayerRef* best = nullptr;
        double best_sq = range * range;
        for (const auto& p : players) {
            if (p.spectator) {
                continue;
            }
            const double dx = p.x - cx;
            const double dz = p.z - cz;
            const double dist = dx * dx + dz * dz;
            if (dist < best_sq) {
                best_sq = dist;
                best = &p;
            }
        }
        return best;
    };

    switch (d.phase) {
        case Phase::holding_pattern: {
            double dist = 0.0;
            if (st.has_target_location) {
                const double dx = st.target_x - d.x;
                const double dy = st.target_y - d.y;
                const double dz = st.target_z - d.z;
                dist = dx * dx + dy * dy + dz * dz;
            }
            if (dist < 100.0 || dist > 22500.0 || d.collided_horizontally || d.collided_vertically) {
                // findNewTarget
                if (st.current_path.valid() && st.current_path.finished()) {
                    const auto* player = nearest_player(kPodiumX, kPodiumZ, 64.0);
                    const double player_dist =
                        player != nullptr
                            ? ((player->x - kPodiumX) * (player->x - kPodiumX) +
                               (player->z - kPodiumZ) * (player->z - kPodiumZ)) / 512.0
                            : 64.0;
                    const int crystals = alive_crystals;
                    if (rand.next_int(crystals + 3) == 0) {
                        set_phase(d, Phase::landing_approach);
                        return;
                    }
                    if (player != nullptr &&
                        (rand.next_int(std::abs(static_cast<int>(player_dist)) + 2) == 0 ||
                         rand.next_int(crystals + 2) == 0)) {
                        // strafePlayer
                        set_phase(d, Phase::strafe_player);
                        st.has_attack_target = true;
                        st.attack_target = player->entity_id;
                        st.attack_target_x = player->x;
                        st.attack_target_y = player->y;
                        st.attack_target_z = player->z;
                        init_path_points(d, sea_level, ground);
                        const int from = nearest_path_point_index(d, d.x, d.y, d.z, alive_crystals);
                        const int to = nearest_path_point_index(d, player->x, player->y, player->z,
                                                               alive_crystals);
                        const double hd = std::sqrt((player->x - d.x) * (player->x - d.x) +
                                                    (player->z - d.z) * (player->z - d.z));
                        const double lift = std::min(0.4000000059604645 + hd / 80.0 - 1.0, 10.0);
                        // 目标点：玩家所在列上方（lift 抬高）
                        const int ty = static_cast<int>(player->y + lift);
                        // 借用 path_points 之外的临时终点：直接走 andThen 不可行时退化为 findPath
                        if (auto path = find_path(d, from, to, std::nullopt, alive_crystals)) {
                            st.current_path = std::move(*path);
                            st.current_path.increment_index();
                            navigate_to_next_path_node(d, rand);
                        }
                        (void)ty;
                        return;
                    }
                }
                if (!st.current_path.valid() || st.current_path.finished()) {
                    init_path_points(d, sea_level, ground);
                    const int j = nearest_path_point_index(d, d.x, d.y, d.z, alive_crystals);
                    int k = j;
                    if (rand.next_int(8) == 0) {
                        st.clockwise = !st.clockwise;
                        k = j + 6;
                    }
                    k = st.clockwise ? k + 1 : k - 1;
                    if (alive_crystals >= 0) {
                        k %= 12;
                        if (k < 0) {
                            k += 12;
                        }
                    } else {
                        k = k - 12;
                        k = k & 7;
                        k = k + 12;
                    }
                    if (auto path = find_path(d, j, k, std::nullopt, alive_crystals)) {
                        st.current_path = std::move(*path);
                        st.current_path.increment_index();
                    }
                }
                navigate_to_next_path_node(d, rand);
            }
            break;
        }
        case Phase::landing_approach: {
            double dist = 0.0;
            if (st.has_target_location) {
                const double dx = st.target_x - d.x;
                const double dy = st.target_y - d.y;
                const double dz = st.target_z - d.z;
                dist = dx * dx + dy * dy + dz * dz;
            }
            if (dist < 100.0 || dist > 22500.0 || d.collided_horizontally || d.collided_vertically) {
                if (!st.current_path.valid() || st.current_path.finished()) {
                    init_path_points(d, sea_level, ground);
                    const int from = nearest_path_point_index(d, d.x, d.y, d.z, alive_crystals);
                    const auto* player = nearest_player(kPodiumX, kPodiumZ, 128.0);
                    int to = 0;
                    if (player != nullptr) {
                        const double len = std::sqrt(player->x * player->x + player->z * player->z);
                        const double nx = len > 1e-9 ? player->x / len : 0.0;
                        const double nz = len > 1e-9 ? player->z / len : 0.0;
                        to = nearest_path_point_index(d, -nx * 40.0, 105.0, -nz * 40.0,
                                                      alive_crystals);
                    } else {
                        to = nearest_path_point_index(d, 40.0, kPodiumY, 0.0, alive_crystals);
                    }
                    if (auto path = find_path(d, from, to, std::nullopt, alive_crystals)) {
                        st.current_path = std::move(*path);
                        st.current_path.increment_index();
                    }
                }
                navigate_to_next_path_node(d, rand);
                if (st.current_path.valid() && st.current_path.finished()) {
                    set_phase(d, Phase::landing);
                }
            }
            break;
        }
        case Phase::landing: {
            if (!st.has_target_location) {
                st.has_target_location = true;
                st.target_x = kPodiumX;
                st.target_y = kPodiumY;
                st.target_z = kPodiumZ;
            }
            const double dx = st.target_x - d.x;
            const double dy = st.target_y - d.y;
            const double dz = st.target_z - d.z;
            if (dx * dx + dy * dy + dz * dz < 1.0) {
                st.flame_count = 0;
                set_phase(d, Phase::sitting_scanning);
            }
            break;
        }
        case Phase::takeoff: {
            if (!st.first_tick && st.current_path.valid()) {
                const double dx = d.x - kPodiumX;
                const double dy = d.y - kPodiumY;
                const double dz = d.z - kPodiumZ;
                if (dx * dx + dy * dy + dz * dz > 100.0) {
                    set_phase(d, Phase::holding_pattern);
                }
            } else {
                st.first_tick = false;
                init_path_points(d, sea_level, ground);
                const int from = nearest_path_point_index(d, d.x, d.y, d.z, alive_crystals);
                // getHeadLookVec 的近似：取当前朝向的反方向 40 格
                const double yaw_rad = static_cast<double>(d.yaw) * 0.017453292;
                const double lx = std::sin(yaw_rad);
                const double lz = -std::cos(yaw_rad);
                int to = nearest_path_point_index(d, -lx * 40.0, 105.0, -lz * 40.0, alive_crystals);
                if (alive_crystals > 0) {
                    to %= 12;
                    if (to < 0) {
                        to += 12;
                    }
                } else {
                    to = to - 12;
                    to = to & 7;
                    to = to + 12;
                }
                if (auto path = find_path(d, from, to, std::nullopt, alive_crystals)) {
                    st.current_path = std::move(*path);
                    st.current_path.increment_index();
                    navigate_to_next_path_node(d, rand);
                }
            }
            break;
        }
        case Phase::sitting_scanning: {
            ++st.scanning_time;
            const PlayerRef* player = nullptr;
            double best = 20.0 * 20.0;
            for (const auto& p : players) {
                if (p.spectator) {
                    continue;
                }
                const double dx = p.x - d.x;
                const double dz = p.z - d.z;
                const double dy = p.y - d.y;
                const double dist = dx * dx + dy * dy + dz * dz;
                if (dist < best) {
                    best = dist;
                    player = &p;
                }
            }
            if (player != nullptr) {
                if (st.scanning_time > 25) {
                    set_phase(d, Phase::sitting_attacking);
                } else {
                    const double tx = player->x - d.x;
                    const double tz = player->z - d.z;
                    const double len = std::sqrt(tx * tx + tz * tz);
                    const double nx = len > 1e-9 ? tx / len : 0.0;
                    const double nz = len > 1e-9 ? tz / len : 0.0;
                    const double yaw_rad = static_cast<double>(d.yaw) * 0.017453292;
                    const double fx = std::sin(yaw_rad);
                    const double fz = -std::cos(yaw_rad);
                    const float dot = static_cast<float>(fx * nx + fz * nz);
                    const float angle =
                        static_cast<float>(std::acos(std::clamp(static_cast<double>(dot), -1.0, 1.0)) *
                                           (180.0 / 3.14159265358979323846)) + 0.5f;
                    if (angle < 0.0f || angle > 10.0f) {
                        const double d0 = player->x - d.x;
                        const double d1 = player->z - d.z;
                        const double turn = clamp_double(
                            wrap_degrees(180.0 - std::atan2(d0, d1) * (180.0 / 3.14159265358979323846) -
                                         static_cast<double>(d.yaw)),
                            -100.0, 100.0);
                        d.random_yaw_velocity *= 0.8f;
                        float f2 = static_cast<float>(std::sqrt(d0 * d0 + d1 * d1)) + 1.0f;
                        const float f3 = f2;
                        if (f2 > 40.0f) {
                            f2 = 40.0f;
                        }
                        d.random_yaw_velocity = static_cast<float>(
                            static_cast<double>(d.random_yaw_velocity) +
                            turn * (static_cast<double>(0.7f / f2 / f3)));
                        d.yaw += d.random_yaw_velocity;
                    }
                }
            } else if (st.scanning_time >= 100) {
                set_phase(d, Phase::takeoff);
                const PlayerRef* far = nullptr;
                double far_best = 150.0 * 150.0;
                for (const auto& p : players) {
                    if (p.spectator) {
                        continue;
                    }
                    const double dx = p.x - d.x;
                    const double dz = p.z - d.z;
                    const double dy = p.y - d.y;
                    const double dist = dx * dx + dy * dy + dz * dz;
                    if (dist < far_best) {
                        far_best = dist;
                        far = &p;
                    }
                }
                if (far != nullptr) {
                    set_phase(d, Phase::charging_player);
                    st.has_target_location = true;
                    st.target_x = far->x;
                    st.target_y = far->y;
                    st.target_z = far->z;
                }
            }
            break;
        }
        case Phase::sitting_attacking: {
            if (st.attacking_ticks++ >= 40) {
                set_phase(d, Phase::sitting_flaming);
            }
            break;
        }
        case Phase::sitting_flaming: {
            ++st.flame_ticks;
            if (st.flame_ticks >= 200) {
                if (st.flame_count >= 4) {
                    set_phase(d, Phase::takeoff);
                } else {
                    set_phase(d, Phase::sitting_scanning);
                }
            } else if (st.flame_ticks == 10) {
                // 龙息云落点：头部前 2.5 格，向下找到第一个非空气方块的上方
                const double hx = d.x;
                const double hz = d.z;
                const double len = std::sqrt((hx - d.x) * (hx - d.x) + (hz - d.z) * (hz - d.z));
                (void)len;
                double cx = d.x;
                double cz = d.z;
                double cy = d.y + 1.0;
                for (int guard = 0; guard < 128 && cy >= 0.0; ++guard) {
                    const auto by = static_cast<std::int32_t>(std::floor(cy));
                    const auto bx = static_cast<std::int32_t>(std::floor(cx));
                    const auto bz = static_cast<std::int32_t>(std::floor(cz));
                    if (ground(bx, bz) >= by) {
                        break;
                    }
                    cy -= 1.0;
                }
                events.flame_cloud = true;
                events.cloud_x = cx;
                events.cloud_y = std::floor(cy) + 1.0;
                events.cloud_z = cz;
            }
            break;
        }
        case Phase::charging_player: {
            if (!st.has_target_location) {
                set_phase(d, Phase::holding_pattern);
            } else if (st.time_since_charge > 0 && st.time_since_charge++ >= 10) {
                set_phase(d, Phase::holding_pattern);
            } else {
                const double dx = st.target_x - d.x;
                const double dy = st.target_y - d.y;
                const double dz = st.target_z - d.z;
                const double dist = dx * dx + dy * dy + dz * dz;
                if (dist < 100.0 || dist > 22500.0 || d.collided_horizontally ||
                    d.collided_vertically) {
                    ++st.time_since_charge;
                }
            }
            break;
        }
        case Phase::strafe_player: {
            if (!st.has_attack_target) {
                set_phase(d, Phase::holding_pattern);
                break;
            }
            if (st.current_path.valid() && st.current_path.finished()) {
                const double hd = std::sqrt((st.attack_target_x - d.x) * (st.attack_target_x - d.x) +
                                            (st.attack_target_z - d.z) * (st.attack_target_z - d.z));
                const double lift = std::min(0.4000000059604645 + hd / 80.0 - 1.0, 10.0);
                st.has_target_location = true;
                st.target_x = st.attack_target_x;
                st.target_y = st.attack_target_y + lift;
                st.target_z = st.attack_target_z;
            }
            double dist = 0.0;
            if (st.has_target_location) {
                const double dx = st.target_x - d.x;
                const double dy = st.target_y - d.y;
                const double dz = st.target_z - d.z;
                dist = dx * dx + dy * dy + dz * dz;
            }
            if (dist < 100.0 || dist > 22500.0) {
                if (!st.current_path.valid() || st.current_path.finished()) {
                    init_path_points(d, sea_level, ground);
                    const int i = nearest_path_point_index(d, d.x, d.y, d.z, alive_crystals);
                    int j = i;
                    if (rand.next_int(8) == 0) {
                        st.holding_pattern_clockwise = !st.holding_pattern_clockwise;
                        j = i + 6;
                    }
                    j = st.holding_pattern_clockwise ? j + 1 : j - 1;
                    if (alive_crystals > 0) {
                        j %= 12;
                        if (j < 0) {
                            j += 12;
                        }
                    } else {
                        j = j - 12;
                        j = j & 7;
                        j = j + 12;
                    }
                    if (auto path = find_path(d, i, j, std::nullopt, alive_crystals)) {
                        st.current_path = std::move(*path);
                        st.current_path.increment_index();
                    }
                }
                navigate_to_next_path_node(d, rand);
            }
            // 龙息弹：64 格内且可见时蓄力 5 tick，朝向偏差 < 10° 才喷
            const double tdx = st.attack_target_x - d.x;
            const double tdy = st.attack_target_y - d.y;
            const double tdz = st.attack_target_z - d.z;
            if (tdx * tdx + tdy * tdy + tdz * tdz < 4096.0) {
                ++st.fireball_charge;
                const double len = std::sqrt(tdx * tdx + tdz * tdz);
                const double nx = len > 1e-9 ? tdx / len : 0.0;
                const double nz = len > 1e-9 ? tdz / len : 0.0;
                const double yaw_rad = static_cast<double>(d.yaw) * 0.017453292;
                const double fx = std::sin(yaw_rad);
                const double fz = -std::cos(yaw_rad);
                const float dot = static_cast<float>(fx * nx + fz * nz);
                float angle = static_cast<float>(
                    std::acos(std::clamp(static_cast<double>(dot), -1.0, 1.0)) *
                    (180.0 / 3.14159265358979323846));
                angle += 0.5f;
                if (st.fireball_charge >= 5 && angle >= 0.0f && angle < 10.0f) {
                    events.fireball = true;
                    events.fireball_x = d.x;
                    events.fireball_y = d.y + 2.0;
                    events.fireball_z = d.z;
                    events.fireball_dx = st.attack_target_x - events.fireball_x;
                    events.fireball_dy = st.attack_target_y + 0.9 - events.fireball_y;
                    events.fireball_dz = st.attack_target_z - events.fireball_z;
                    st.fireball_charge = 0;
                    while (st.current_path.valid() && !st.current_path.finished()) {
                        st.current_path.increment_index();
                    }
                    set_phase(d, Phase::holding_pattern);
                }
            } else if (st.fireball_charge > 0) {
                --st.fireball_charge;
            }
            break;
        }
        case Phase::dying: {
            ++st.time;
            if (!st.has_target_location) {
                st.has_target_location = true;
                st.target_x = kPodiumX;
                st.target_y = kPodiumY;
                st.target_z = kPodiumZ;
            }
            const double dx = st.target_x - d.x;
            const double dy = st.target_y - d.y;
            const double dz = st.target_z - d.z;
            const double dist = dx * dx + dy * dy + dz * dz;
            if (dist >= 100.0 && dist <= 22500.0 && !d.collided_horizontally &&
                !d.collided_vertically) {
                d.health = 1.0f;
            } else {
                d.health = 0.0f;
            }
            break;
        }
        case Phase::hover: {
            if (!st.has_target_location) {
                st.has_target_location = true;
                st.target_x = d.x;
                st.target_y = d.y;
                st.target_z = d.z;
            }
            break;
        }
    }
}

// EntityDragon.onLivingUpdate 的服务端移动部分（noClip = true，无碰撞）
inline void apply_movement(Dragon& d, const DragonEvents& events) {
    (void)events;
    auto& st = d.state;
    if (!st.has_target_location) {
        return;
    }
    const double d6 = st.target_x - d.x;
    const double d7 = st.target_y - d.y;
    const double d8 = st.target_z - d.z;
    const double d3 = d6 * d6 + d7 * d7 + d8 * d8;
    const float f5 = max_rise_or_fall(d.phase);
    const double horizontal = std::sqrt(d6 * d6 + d8 * d8);
    const double rise = clamp_double(d7 / horizontal, -static_cast<double>(f5),
                                     static_cast<double>(f5));
    d.motion_y += rise * 0.10000000149011612;
    d.yaw = static_cast<float>(wrap_degrees(static_cast<double>(d.yaw)));
    const double turn = clamp_double(
        wrap_degrees(180.0 - std::atan2(d6, d8) * (180.0 / 3.14159265358979323846) -
                     static_cast<double>(d.yaw)),
        -50.0, 50.0);

    // vec3d1 = 目标方向归一化；vec3d2 = 当前朝向+竖直动量归一化
    const double l1 = std::sqrt(d6 * d6 + d7 * d7 + d8 * d8);
    const double n1x = l1 > 1e-9 ? d6 / l1 : 0.0;
    const double n1y = l1 > 1e-9 ? d7 / l1 : 0.0;
    const double n1z = l1 > 1e-9 ? d8 / l1 : 0.0;
    const double yaw_rad = static_cast<double>(d.yaw) * 0.017453292;
    double v2x = std::sin(yaw_rad);
    double v2y = d.motion_y;
    double v2z = -std::cos(yaw_rad);
    const double l2 = std::sqrt(v2x * v2x + v2y * v2y + v2z * v2z);
    if (l2 > 1e-9) {
        v2x /= l2;
        v2y /= l2;
        v2z /= l2;
    }
    const float dot = static_cast<float>(v2x * n1x + v2y * n1y + v2z * n1z);
    const float f7 = std::max((dot + 0.5f) / 1.5f, 0.0f);
    d.random_yaw_velocity *= 0.8f;
    d.random_yaw_velocity = static_cast<float>(static_cast<double>(d.random_yaw_velocity) +
                                                turn * static_cast<double>(yaw_factor(d)));
    d.yaw += d.random_yaw_velocity * 0.1f;
    const float f8 = static_cast<float>(2.0 / (d3 + 1.0));

    // moveRelative(0, 0, -1, 0.06 * (f7*f8 + (1-f8)))
    const float friction = 0.06f * (f7 * f8 + (1.0f - f8));
    // strafe=0 up=0 forward=-1：f = 1 → 归一化后直接乘 friction
    const double forward = -1.0 * static_cast<double>(friction);
    const double f1 = std::sin(static_cast<double>(d.yaw) * 0.017453292);
    const double f2 = std::cos(static_cast<double>(d.yaw) * 0.017453292);
    d.motion_x += 0.0 * f2 - forward * f1;
    d.motion_z += forward * f2 + 0.0 * f1;

    const double scale = d.slowed ? 0.800000011920929 : 1.0;
    d.x += d.motion_x * scale;
    d.y += d.motion_y * scale;
    d.z += d.motion_z * scale;

    // 速度阻尼：f10 = (dot(速度方向, 朝向) + 1) / 2 → 0.8 + 0.15*f10
    const double ml = std::sqrt(d.motion_x * d.motion_x + d.motion_y * d.motion_y +
                                d.motion_z * d.motion_z);
    double m3x = 0.0;
    double m3y = 0.0;
    double m3z = 0.0;
    if (ml > 1e-9) {
        m3x = d.motion_x / ml;
        m3y = d.motion_y / ml;
        m3z = d.motion_z / ml;
    }
    float f10 = (static_cast<float>(m3x * v2x + m3y * v2y + m3z * v2z) + 1.0f) / 2.0f;
    f10 = 0.8f + 0.15f * f10;
    d.motion_x *= static_cast<double>(f10);
    d.motion_z *= static_cast<double>(f10);
    d.motion_y *= 0.9100000262260437;
}

// attackEntityFromPart 的伤害结算：
//   非头部 → damage/4 + min(damage,1)；静止阶段被箭射中 → 0 伤害
//   仅玩家/爆炸来源生效；致死且非静止 → 锁 1 血进 DYING；
//   静止阶段累计受伤超过 25% 最大生命 → TAKEOFF
struct DragonHurt {
    bool accepted{false};   // 伤害被受理（无论是否扣血）
    float damage_applied{0.0f};
    bool died{false};
    bool takeoff{false};
};

[[nodiscard]] inline DragonHurt apply_part_damage(Dragon& d, bool head_part, bool from_arrow,
                                                  bool from_player, float damage) {
    DragonHurt out;
    // PhaseSittingBase.getAdjustedDamage：静止时被箭射中 → 0 伤害
    if (from_arrow && is_stationary(d.phase)) {
        damage = 0.0f;
    }
    if (!head_part) {
        damage = damage / 4.0f + std::min(damage, 1.0f);
    }
    if (damage < 0.01f) {
        return out;
    }
    out.accepted = true;
    if (!from_player) {
        return out;  // 原版只有玩家/爆炸来源才真正扣血
    }
    const float before = d.health;
    d.health -= damage;
    out.damage_applied = damage;
    if (d.health <= 0.0f && !is_stationary(d.phase)) {
        d.health = 1.0f;
        set_phase(d, Phase::dying);
        out.died = true;
    }
    if (is_stationary(d.phase)) {
        d.sitting_damage_received =
            static_cast<int>(static_cast<float>(d.sitting_damage_received) + (before - d.health));
        if (static_cast<float>(d.sitting_damage_received) > 0.25f * kMaxHealth) {
            d.sitting_damage_received = 0;
            set_phase(d, Phase::takeoff);
            out.takeoff = true;
        }
    }
    return out;
}

// onDeathUpdate：200 tick 的死亡序列，返回本 tick 应掉落的经验值（0 = 无）。
// 原版在第 200 tick 会**同时**触发两段：150 之后的每 5 tick 一段（0.08），
// 以及序列末尾的 0.2 一段——两者相加恰好等于 i（首杀 12000 / 复杀 500）。
[[nodiscard]] inline int update_death(Dragon& d, bool mob_loot, bool previously_killed) {
    ++d.death_ticks;
    if (!mob_loot) {
        return 0;
    }
    const int total = previously_killed ? 500 : 12000;
    int dropped = 0;
    if (d.death_ticks > 150 && d.death_ticks % 5 == 0) {
        dropped += static_cast<int>(static_cast<float>(total) * 0.08f);
    }
    if (d.death_ticks == kDeathTicks) {
        dropped += static_cast<int>(static_cast<float>(total) * 0.2f);
    }
    return dropped;
}

}  // namespace cyane::world::dragon
