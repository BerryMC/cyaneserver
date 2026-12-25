#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "cyane/core/config.hpp"
#include "cyane/game/command.hpp"
#include "cyane/game/server.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/net/player_hub.hpp"
#include "cyane/proto/frame.hpp"
#include "cyane/proto/packet_ids.hpp"
#include <atomic>
#include <filesystem>
#include <format>
#include <unistd.h>
#include "test_framework.hpp"
#include "test_net_client.hpp"

namespace {

// 起一个监听内核分配端口、单 I/O 线程的实例，析构时保证停机
class TestServer {
public:
    explicit TestServer(std::unique_ptr<cyane::Server> server) : server_{std::move(server)} {
        runner_ = std::jthread{[this] { server_->run(0); }};
        for (int attempt = 0; attempt < 400 && bound_port() == 0; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        }
    }

    ~TestServer() {
        server_->request_stop();
        if (runner_.joinable()) {
            runner_.join();
        }
    }

    TestServer(const TestServer&) = delete;
    TestServer& operator=(const TestServer&) = delete;

    [[nodiscard]] std::uint16_t bound_port() const noexcept { return server_->network().bound_port(); }
    [[nodiscard]] bool ready() const noexcept { return bound_port() != 0; }
    [[nodiscard]] bool is_online_mode() const noexcept { return server_->config().online_mode; }
    [[nodiscard]] cyane::Server* server() const noexcept { return server_.get(); }

private:
    std::unique_ptr<cyane::Server> server_;
    std::jthread runner_;
};

[[nodiscard]] std::unique_ptr<TestServer> make_server(std::string_view extra = {}) {
    // 每个 server 用独立世界目录：避免测试之间通过 world/level.dat 互相污染
    static std::atomic<int> counter{0};
    const auto dir = std::filesystem::temp_directory_path() /
                     std::format("cyane-ping-{}-{}", ::getpid(), counter.fetch_add(1));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    const std::string text = std::string{
                                 "[network]\nbind = \"127.0.0.1\"\nport = 0\nio_threads = 1\nmotd = "
                                 "\"IntegrationTest\"\n"} +
                             std::string{extra} +
                             std::format("[server]\ntick_rate = 100\nmax_players = 12\n"
                                         "worker_threads = 1\nworld_dir = \"{}\"\n"
                                         "player_data_dir = \"{}/playerdata\"\n"
                                         "[log]\nfile = \"\"\n", dir.string(), dir.string());
    auto config = cyane::Config::parse(text);
    if (!config) {
        return nullptr;
    }
    auto settings = cyane::ServerConfig::from(*config);
    if (!settings) {
        return nullptr;
    }
    auto server = cyane::Server::create(std::move(*settings));
    if (!server) {
        return nullptr;
    }
    return std::make_unique<TestServer>(std::move(*server));
}

[[nodiscard]] cyane::Bytes handshake_frame(std::uint16_t port, std::int32_t protocol, std::int32_t next_state) {
    cyane::ByteWriter handshake;
    handshake.varint(protocol);
    handshake.string("127.0.0.1");
    handshake.u16(port);
    handshake.varint(next_state);
    cyane::Bytes frame;
    cyane::proto::encode_frame(frame, cyane::proto::handshake_sb::kHandshake, handshake.data(), -1);
    return frame;
}

[[nodiscard]] cyane::Bytes frame_with(std::int32_t packet_id, const cyane::ByteWriter& fields) {
    cyane::Bytes frame;
    cyane::proto::encode_frame(frame, packet_id, fields.data(), -1);
    return frame;
}

}

CYANE_TEST(integration_handshake_status_ping_pong) {
    auto server = make_server("[network]\nonline_mode = false\n");
    CYANE_CHECK(server != nullptr);
    if (server == nullptr || !server->ready()) {
        return;
    }
    const std::uint16_t port = server->bound_port();

    auto client = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(client.has_value());
    if (!client) {
        return;
    }

    cyane::Bytes request = handshake_frame(port, cyane::proto::kProtocolVersion, 1);
    cyane::append(request, frame_with(cyane::proto::status_sb::kRequest, {}));
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{request}));

    auto response = client->receive_packet();
    CYANE_CHECK(response.has_value());
    if (!response) {
        return;
    }
    cyane::ByteReader reader{*response};
    CYANE_CHECK_EQ(reader.varint().value_or(-1), cyane::proto::status_cb::kResponse);
    const std::string json = reader.string().value_or("");
    CYANE_CHECK(json.find(R"("max":12)") != std::string::npos);
    CYANE_CHECK(json.find("IntegrationTest") != std::string::npos);
    CYANE_CHECK(json.find(R"("protocol":340)") != std::string::npos);
    CYANE_CHECK(json.find(R"("name":"1.12.2")") != std::string::npos);

    cyane::ByteWriter ping;
    ping.i64(0x1122334455667788LL);
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{frame_with(cyane::proto::status_sb::kPing, ping)}));

    auto pong = client->receive_packet();
    CYANE_CHECK(pong.has_value());
    if (!pong) {
        return;
    }
    cyane::ByteReader pong_reader{*pong};
    CYANE_CHECK_EQ(pong_reader.varint().value_or(-1), cyane::proto::status_cb::kPong);
    CYANE_CHECK_EQ(pong_reader.i64().value_or(0), 0x1122334455667788LL);
}

CYANE_TEST(integration_login_start_enters_world) {
    auto server = make_server("online_mode = false\n");
    CYANE_CHECK(server != nullptr);
    if (server == nullptr || !server->ready()) {
        return;
    }
    CYANE_CHECK(!server->is_online_mode());
    const std::uint16_t port = server->bound_port();

    auto client = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(client.has_value());
    if (!client) {
        return;
    }

    cyane::Bytes request = handshake_frame(port, cyane::proto::kProtocolVersion, 2);
    cyane::ByteWriter login;
    login.string("Notch");
    cyane::append(request, frame_with(cyane::proto::login_sb::kLoginStart, login));
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{request}));

    // 首包若是 SetCompression，则读取阈值并切到压缩帧
    auto response = client->receive_packet();
    if (!response) {
        return;
    }
    cyane::ByteReader reader{*response};
    const std::int32_t first_id = reader.varint().value_or(-1);
    bool compression = false;
    if (first_id == cyane::proto::login_cb::kSetCompression) {
        compression = true;
        (void)reader.varint();  // threshold
        response = client->receive_compressed_packet();
        if (!response) {
            return;
        }
        reader = cyane::ByteReader{*response};
    }
    CYANE_CHECK_EQ(reader.varint().value_or(-1), cyane::proto::login_cb::kSuccess);
    const std::string uuid = reader.string().value_or("");
    const std::string name = reader.string().value_or("");
    CYANE_CHECK_EQ(name, "Notch");
    CYANE_CHECK_EQ(uuid.size(), 36u);
    const auto respond_keepalive = [&](cyane::ByteReader& pr) {
        const auto id = pr.i64();
        if (!id) {
            return;
        }
        cyane::ByteWriter fields;
        fields.i64(*id);
        if (compression) {
            (void)client->send_compressed_packet(cyane::proto::play_sb::kKeepAlive, fields.data());
        } else {
            (void)client->send_bytes(cyane::ByteSpan{
                frame_with(cyane::proto::play_sb::kKeepAlive, fields)});
        }
    };

    // 进入 play：应看到 JoinGame、ChunkData、PlayerPositionLook，且不断开。
    // 区块按 tick 限流（2/tick @10Hz ≈ 20/s）在传送包之后陆续到达
    bool saw_join_game = false;
    bool saw_chunk = false;
    bool saw_position_look = false;
    bool saw_disconnect = false;
    std::int32_t own_entity_id = 0;
    for (int i = 0; i < 2000 && (!saw_chunk || !saw_position_look); ++i) {
        auto packet = client->receive_compressed_packet();
        if (!packet) {
            break;
        }
        cyane::ByteReader pr{*packet};
        const std::int32_t id = pr.varint().value_or(-1);
        if (id == cyane::proto::play_cb::kJoinGame) {
            saw_join_game = true;
            own_entity_id = pr.i32().value_or(0);
        } else if (id == cyane::proto::play_cb::kKeepAlive) {
            respond_keepalive(pr);
        } else if (id == cyane::proto::play_cb::kChunkData) {
            saw_chunk = true;
        } else if (id == cyane::proto::play_cb::kPlayerPositionLook) {
            saw_position_look = true;
        } else if (id == cyane::proto::play_cb::kDisconnect) {
            saw_disconnect = true;
            break;
        }
    }
    CYANE_CHECK(saw_join_game);
    CYANE_CHECK(saw_chunk);
    CYANE_CHECK(saw_position_look);
    CYANE_CHECK(!saw_disconnect);

    // 创造模式放入橡木木板 → inventory_changed 进度奖励解锁 stick 配方 → UnlockRecipes ADD
    cyane::ByteWriter creative;
    creative.i16(36);  // 热区第一格
    cyane::item::write_slot(creative, cyane::item::ItemStack{5, 64, 0});
    if (compression) {
        CYANE_CHECK(client->send_compressed_packet(
            cyane::proto::play_sb::kCreativeInventoryAction, creative.data()));
    } else {
        CYANE_CHECK(client->send_bytes(cyane::ByteSpan{
            frame_with(cyane::proto::play_sb::kCreativeInventoryAction, creative)}));
    }
    bool saw_recipe_add = false;
    bool saw_stick_recipe = false;
    bool saw_advancement_info = false;
    bool saw_stick_advancement = false;
    for (int i = 0; i < 20000 &&
                    !(saw_stick_recipe && saw_advancement_info && saw_stick_advancement);
         ++i) {
        auto packet = client->receive_compressed_packet();
        if (!packet) {
            break;
        }
        cyane::ByteReader pr{*packet};
        const auto id = pr.varint().value_or(-1);
        if (id == cyane::proto::play_cb::kDisconnect) {
            break;
        }
        if (id == cyane::proto::play_cb::kKeepAlive) {
            respond_keepalive(pr);
            continue;
        }
        if (id == cyane::proto::play_cb::kAdvancements) {
            saw_advancement_info = true;
            (void)pr.boolean();
            const std::string_view payload{
                reinterpret_cast<const char*>(packet->data()), packet->size()};
            if (payload.find("minecraft:recipes/misc/stick") != std::string_view::npos) {
                saw_stick_advancement = true;
            }
            continue;
        }
        if (id != cyane::proto::play_cb::kUnlockRecipes) {
            continue;
        }
        const auto state = pr.varint().value_or(-1);
        (void)pr.boolean();
        (void)pr.boolean();
        const auto count = pr.varint().value_or(0);
        for (std::int32_t j = 0; j < count; ++j) {
            const auto recipe_id = pr.varint().value_or(-1);
            if (state == 1) {
                saw_recipe_add = true;
                if (recipe_id == 393) {  // minecraft:stick
                    saw_stick_recipe = true;
                }
            }
        }
    }
    CYANE_CHECK(saw_recipe_add);
    CYANE_CHECK(saw_stick_recipe);
    CYANE_CHECK(saw_advancement_info);
    CYANE_CHECK(saw_stick_advancement);
    CYANE_CHECK(own_entity_id != 0);

    auto* srv = server->server();
    CYANE_CHECK(srv != nullptr);
    if (srv == nullptr) {
        return;
    }
    struct ConsoleRecorder : cyane::game::CommandSender {
        std::vector<std::string> messages;
        void send_feedback(std::string_view message, bool /*is_error*/) override {
            messages.emplace_back(message);
        }
        [[nodiscard]] std::string_view name() const noexcept override { return "Server"; }
        [[nodiscard]] bool is_player() const noexcept override { return false; }
        [[nodiscard]] std::uint8_t op_level() const noexcept override { return 4; }
    };
    struct PlayerRecorder : cyane::game::CommandSender {
        std::int32_t entity_id{0};
        void send_feedback(std::string_view, bool) override {}
        [[nodiscard]] std::string_view name() const noexcept override { return "Notch"; }
        [[nodiscard]] bool is_player() const noexcept override { return true; }
        [[nodiscard]] std::uint8_t op_level() const noexcept override { return 4; }
        [[nodiscard]] std::uint32_t player_entity_id() const noexcept override {
            return static_cast<std::uint32_t>(entity_id);
        }
    };
    ConsoleRecorder console;
    auto read_until = [&](auto&& matches, int limit = 20000) {
        for (int i = 0; i < limit; ++i) {
            auto packet = client->receive_compressed_packet();
            if (!packet) {
                return false;
            }
            cyane::ByteReader pr{*packet};
            const auto id = pr.varint().value_or(-1);
            if (id == cyane::proto::play_cb::kKeepAlive) {
                respond_keepalive(pr);
                continue;
            }
            if (id == cyane::proto::play_cb::kDisconnect) {
                return false;
            }
            if (matches(id, pr, *packet)) {
                return true;
            }
        }
        return false;
    };

    // CPacketPlaceRecipe：配方书点击自动摆放（stick 393 → 2×2 网格 + 结果槽 280）
    {
        cyane::ByteWriter craft;
        craft.u8(0);          // 玩家背包窗口
        craft.varint(393);    // minecraft:stick 网络 ID
        craft.boolean(false); // makeAll
        CYANE_CHECK(client->send_compressed_packet(cyane::proto::play_sb::kCraftRecipe,
                                                   craft.data()));
        CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
            if (id != cyane::proto::play_cb::kSetSlot) {
                return false;
            }
            const auto window = pr.u8().value_or(255);
            const auto slot = pr.i16().value_or(-1);
            const auto item_id = pr.i16().value_or(-1);
            return window == 0 && slot == 0 && item_id == 280;
        }));
    }

    // 控制台 /advancement grant：目标连接执行并回发 AdvancementInfo（含 story/root）
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        console, *srv, "advancement grant Notch only minecraft:story/root"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const& raw) {
        if (id != cyane::proto::play_cb::kAdvancements) {
            return false;
        }
        (void)pr.boolean();
        const std::string_view payload{reinterpret_cast<const char*>(raw.data()), raw.size()};
        return payload.find("minecraft:story/root") != std::string_view::npos;
    }));

    // 控制台 /recipe give：UnlockRecipes ADD 400（stone_pickaxe）
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        console, *srv, "recipe give Notch minecraft:stone_pickaxe"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kUnlockRecipes) {
            return false;
        }
        const auto state = pr.varint().value_or(-1);
        (void)pr.boolean();
        (void)pr.boolean();
        const auto count = pr.varint().value_or(0);
        for (std::int32_t j = 0; j < count; ++j) {
            if (state == 1 && pr.varint().value_or(-1) == 400) {
                return true;
            }
        }
        return false;
    }));

    PlayerRecorder player;
    player.entity_id = own_entity_id;
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        player, *srv, "recipe give Notch minecraft:stone_pickaxe"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kChatMessage) {
            return false;
        }
        const auto json = pr.string().value_or("");
        return json.find("already has a recipe for Stone Pickaxe") != std::string::npos;
    }));

    // 控制台 /recipe take：UnlockRecipes REMOVE 400
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        console, *srv, "recipe take Notch minecraft:stone_pickaxe"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kUnlockRecipes) {
            return false;
        }
        const auto state = pr.varint().value_or(-1);
        (void)pr.boolean();
        (void)pr.boolean();
        const auto count = pr.varint().value_or(0);
        for (std::int32_t j = 0; j < count; ++j) {
            if (state == 2 && pr.varint().value_or(-1) == 400) {
                return true;
            }
        }
        return false;
    }));

    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        player, *srv, "recipe take Notch minecraft:stone_pickaxe"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kChatMessage) {
            return false;
        }
        const auto json = pr.string().value_or("");
        return json.find("doesn't have the recipe for Stone Pickaxe") != std::string::npos;
    }));

    // 玩家发送者 /advancement test：远端结果回发到发送者聊天框
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        player, *srv, "advancement test Notch minecraft:story/root"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kChatMessage) {
            return false;
        }
        const auto json = pr.string().value_or("");
        return json.find("Player Notch has completed advancement 'minecraft:story/root'") !=
               std::string::npos;
    }));

    // 撤销后应收到 AdvancementInfo 移除，test 返回未完成
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        console, *srv, "advancement revoke Notch only minecraft:story/root"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const& raw) {
        if (id != cyane::proto::play_cb::kAdvancements) {
            return false;
        }
        (void)pr.boolean();
        const std::string_view payload{reinterpret_cast<const char*>(raw.data()), raw.size()};
        return payload.find("minecraft:story/root") != std::string_view::npos;
    }));
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        player, *srv, "advancement test Notch minecraft:story/root"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kChatMessage) {
            return false;
        }
        const auto json = pr.string().value_or("");
        return json.find("Player Notch has not completed advancement 'minecraft:story/root'") !=
               std::string::npos;
    }));

    // 仅授予单个 criterion：完成进度并回发成功反馈
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(
        player, *srv, "advancement grant Notch only minecraft:story/root crafting_table"));
    CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
        if (id != cyane::proto::play_cb::kChatMessage) {
            return false;
        }
        const auto json = pr.string().value_or("");
        return json.find(
                   "Granted the criterion 'crafting_table' of advancement 'minecraft:story/root' "
                   "to Notch") != std::string::npos;
    }));

    // GameRules：naturalRegeneration 受伤后按原版饱食度分支回血
    CYANE_CHECK(srv->hub() != nullptr);
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(console, *srv,
                                                        "gamemode survival Notch"));
    if (srv->hub() != nullptr) {
        CYANE_CHECK(srv->hub()->send_damage(static_cast<std::uint32_t>(own_entity_id), 5.0f, 0.0,
                                            0.0));
        CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader& pr, cyane::Bytes const&) {
            if (id != cyane::proto::play_cb::kUpdateHealth) {
                return false;
            }
            const auto health = pr.f32().value_or(0.0f);
            return health > 15.0f && health <= 20.0f;
        }));
    }

    // GameRules：showDeathMessages=true 时 /kill 广播 outOfWorld 死亡消息 + CombatEvent
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(console, *srv, "kill Notch"));
    bool saw_death_combat = false;
    bool saw_death_chat = false;
    for (int i = 0; i < 20000 && !(saw_death_combat && saw_death_chat); ++i) {
        auto packet = client->receive_compressed_packet();
        if (!packet) {
            break;
        }
        cyane::ByteReader pr{*packet};
        const auto id = pr.varint().value_or(-1);
        if (id == cyane::proto::play_cb::kKeepAlive) {
            respond_keepalive(pr);
            continue;
        }
        if (id == cyane::proto::play_cb::kDisconnect) {
            break;
        }
        if (id == cyane::proto::play_cb::kCombatEvent) {
            const auto event = pr.varint().value_or(-1);
            const auto victim = pr.varint().value_or(-1);
            (void)pr.i32();
            const auto message = pr.string().value_or("");
            if (event == 2 && victim == own_entity_id &&
                message.find("death.attack.outOfWorld") != std::string::npos &&
                message.find("Notch") != std::string::npos) {
                saw_death_combat = true;
            }
        } else if (id == cyane::proto::play_cb::kChatMessage) {
            const auto message = pr.string().value_or("");
            if (message.find("death.attack.outOfWorld") != std::string::npos &&
                message.find("Notch") != std::string::npos) {
                saw_death_chat = true;
            }
        }
    }
    CYANE_CHECK(saw_death_combat);
    CYANE_CHECK(saw_death_chat);

    // 重生后关闭 showDeathMessages：CombatEvent 死亡消息为空且不广播死亡聊天
    {
        cyane::ByteWriter respawn;
        respawn.varint(0);
        CYANE_CHECK(client->send_compressed_packet(cyane::proto::play_sb::kClientCommand,
                                                   respawn.data()));
        CYANE_CHECK(read_until([](std::int32_t id, cyane::ByteReader&, cyane::Bytes const&) {
            return id == cyane::proto::play_cb::kRespawn;
        }));
    }
    console.messages.clear();
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(console, *srv,
                                                        "gamerule showDeathMessages false"));
    CYANE_CHECK(!srv->game_rules().get_bool("showDeathMessages"));
    CYANE_CHECK(cyane::game::CommandDispatcher::execute(console, *srv, "kill Notch"));
    bool saw_empty_combat = false;
    bool saw_out_of_world_chat = false;
    for (int i = 0; i < 20000 && !saw_empty_combat; ++i) {
        auto packet = client->receive_compressed_packet();
        if (!packet) {
            break;
        }
        cyane::ByteReader pr{*packet};
        const auto id = pr.varint().value_or(-1);
        if (id == cyane::proto::play_cb::kKeepAlive) {
            respond_keepalive(pr);
            continue;
        }
        if (id == cyane::proto::play_cb::kDisconnect) {
            break;
        }
        if (id == cyane::proto::play_cb::kCombatEvent) {
            const auto event = pr.varint().value_or(-1);
            const auto victim = pr.varint().value_or(-1);
            (void)pr.i32();
            const auto message = pr.string().value_or("");
            if (event == 2 && victim == own_entity_id &&
                message.find("outOfWorld") == std::string::npos) {
                saw_empty_combat = true;
            }
        } else if (id == cyane::proto::play_cb::kChatMessage) {
            const auto message = pr.string().value_or("");
            if (message.find("death.attack.outOfWorld") != std::string::npos) {
                saw_out_of_world_chat = true;
            }
        }
    }
    CYANE_CHECK(saw_empty_combat);
    CYANE_CHECK(!saw_out_of_world_chat);
}

CYANE_TEST(integration_old_protocol_gets_outdated_message) {
    auto server = make_server("[network]\nonline_mode = false\n");
    CYANE_CHECK(server != nullptr);
    if (server == nullptr || !server->ready()) {
        return;
    }
    const std::uint16_t port = server->bound_port();

    auto client = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(client.has_value());
    if (!client) {
        return;
    }

    cyane::Bytes request = handshake_frame(port, 47, 2);
    cyane::ByteWriter login;
    login.string("OldClient");
    cyane::append(request, frame_with(cyane::proto::login_sb::kLoginStart, login));
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{request}));

    auto response = client->receive_packet();
    CYANE_CHECK(response.has_value());
    if (!response) {
        return;
    }
    cyane::ByteReader reader{*response};
    CYANE_CHECK_EQ(reader.varint().value_or(-1), cyane::proto::login_cb::kDisconnect);
    CYANE_CHECK(reader.string().value_or("").find("Outdated client") != std::string::npos);
}

CYANE_TEST(integration_survives_fragmented_and_coalesced_frames) {
    auto server = make_server("[network]\nonline_mode = false\n");
    CYANE_CHECK(server != nullptr);
    if (server == nullptr || !server->ready()) {
        return;
    }
    const std::uint16_t port = server->bound_port();

    auto client = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(client.has_value());
    if (!client) {
        return;
    }

    cyane::Bytes request = handshake_frame(port, cyane::proto::kProtocolVersion, 1);
    cyane::append(request, frame_with(cyane::proto::status_sb::kRequest, {}));

    // 逐字节发送以制造半包
    for (const std::byte value : request) {
        const std::byte single[1]{value};
        CYANE_CHECK(client->send_bytes(cyane::ByteSpan{single}));
        std::this_thread::sleep_for(std::chrono::microseconds{200});
    }
    auto response = client->receive_packet();
    CYANE_CHECK(response.has_value());
    CYANE_CHECK(response.has_value() &&
                cyane::ByteReader{*response}.varint().value_or(-1) == cyane::proto::status_cb::kResponse);
}

CYANE_TEST(integration_rejects_absurd_frame_length) {
    auto server = make_server("[network]\nonline_mode = false\n");
    CYANE_CHECK(server != nullptr);
    if (server == nullptr || !server->ready()) {
        return;
    }
    const std::uint16_t port = server->bound_port();

    auto client = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(client.has_value());
    if (!client) {
        return;
    }

    cyane::Bytes bogus = handshake_frame(port, cyane::proto::kProtocolVersion, 1);
    cyane::append_varint(bogus, 0x7FFFFFFF);
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{bogus}));

    CYANE_CHECK(!client->receive_raw(1).has_value());
}

// 回归（R-022 期间实测）：空文本 + assumeCommand=true 的 TabComplete 曾让
// handle_tab_complete 的 substr(1) 抛 out_of_range 并 terminate 整个进程。
// 现在处理器有守卫 + handle_play 有异常兜底：连接最多被断，进程必须活着。
CYANE_TEST(integration_malformed_tab_complete_does_not_kill_server) {
    auto server = make_server("online_mode = false\n");
    CYANE_CHECK(server != nullptr);
    if (server == nullptr || !server->ready()) {
        return;
    }
    const std::uint16_t port = server->bound_port();

    auto client = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(client.has_value());
    if (!client) {
        return;
    }
    cyane::Bytes request = handshake_frame(port, cyane::proto::kProtocolVersion, 2);
    cyane::ByteWriter login;
    login.string("Fuzzer");
    cyane::append(request, frame_with(cyane::proto::login_sb::kLoginStart, login));
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{request}));

    // 读到 LoginSuccess（首包 SetCompression 未压缩，与既有登录测试一致）。
    // 服务端 accept/登录处理是异步的，慢机器（尤其 ASan）下首包可能晚到，这里轮询等待。
    std::optional<cyane::Bytes> first;
    for (int attempt = 0; attempt < 20 && !first; ++attempt) {
        first = client->receive_packet();
        if (!first) {
            std::this_thread::sleep_for(std::chrono::milliseconds{25});
        }
    }
    CYANE_CHECK(first.has_value());
    bool entered = false;
    if (first) {
        cyane::ByteReader pr{*first};
        if (pr.varint().value_or(-1) == cyane::proto::login_cb::kSetCompression) {
            auto second = client->receive_compressed_packet();
            if (second) {
                cyane::ByteReader sr{*second};
                entered = sr.varint().value_or(-1) == cyane::proto::login_cb::kSuccess;
            }
        }
    }
    CYANE_CHECK(entered);

    // 畸形 TabComplete：text="" + assumeCommand=true（曾触发 substr 越界）
    cyane::ByteWriter evil;
    evil.string("");      // 空文本
    evil.u8(1);           // assumeCommand=true
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{frame_with(cyane::proto::play_sb::kTabComplete, evil)}));
    // 混着再发一条合法的（防连接被断后仍"通过"）
    cyane::ByteWriter hello;
    hello.string("hi");
    hello.u8(0);
    CYANE_CHECK(client->send_bytes(cyane::ByteSpan{frame_with(cyane::proto::play_sb::kTabComplete, hello)}));

    // 服务端必须仍然活着：status ping 能正常应答
    auto prober = cyane::test::TestClient::connect("127.0.0.1", port);
    CYANE_CHECK(prober.has_value());
    if (!prober) {
        return;
    }
    cyane::Bytes status_request = handshake_frame(port, cyane::proto::kProtocolVersion, 1);
    cyane::append(status_request, frame_with(cyane::proto::status_sb::kRequest, {}));
    CYANE_CHECK(prober->send_bytes(cyane::ByteSpan{status_request}));
    auto response = prober->receive_packet();
    CYANE_CHECK(response.has_value());
    if (response) {
        cyane::ByteReader rr{*response};
        CYANE_CHECK_EQ(rr.varint().value_or(-1), cyane::proto::status_cb::kResponse);
    }
}
