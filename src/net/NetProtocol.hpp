#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace horror {

inline constexpr uint32_t NET_PROTOCOL_MAGIC = 0x534E4332u; // "SNC2"
inline constexpr uint8_t NET_PROTOCOL_VERSION = 4;
inline constexpr uint16_t DEFAULT_COOP_PORT = 7777;
inline constexpr uint16_t DEFAULT_LAN_DISCOVERY_PORT = 7778;
inline constexpr size_t MAX_PACKET_SIZE = 1400;
inline constexpr size_t MAX_UDP_BUFFER_SIZE = 4096;
// How long a lost in-match player may reconnect (server reservation and client retry window).
inline constexpr float RECONNECT_GRACE_SEC = 60.0f;

enum class PacketType : uint8_t {
    Hello = 1,
    Welcome,
    ClientInput,
    WorldSnapshot,
    ReliableEvent,
    ReliableAck,
    Voice,
    Ping,
    Pong,
    LanBeacon,
    LobbyState = 11,
    LobbyAction = 12
};

// NetClientInput flag bits
inline constexpr uint16_t INPUT_SPRINT             = 1u << 0;
inline constexpr uint16_t INPUT_CROUCH             = 1u << 1;
inline constexpr uint16_t INPUT_INTERACT_PRESSED   = 1u << 2;
inline constexpr uint16_t INPUT_INTERACT_HELD      = 1u << 3;
inline constexpr uint16_t INPUT_FLASHLIGHT_PRESSED = 1u << 4;
inline constexpr uint16_t INPUT_GLOWSTICK_PRESSED  = 1u << 5;
inline constexpr uint16_t INPUT_RADIO_PING_PRESSED = 1u << 6;
inline constexpr uint16_t INPUT_WALKIE_HELD        = 1u << 7;
inline constexpr uint16_t INPUT_LOCKER_TOGGLE      = 1u << 8;
inline constexpr uint16_t INPUT_DECOY_PRESSED      = 1u << 9;
inline constexpr uint16_t INPUT_FLASHBANG_PRESSED  = 1u << 10;

// NetPlayerState flag bits
inline constexpr uint16_t PFLAG_FLASHLIGHT      = 1u << 0;
inline constexpr uint16_t PFLAG_CROUCHING       = 1u << 1;
inline constexpr uint16_t PFLAG_SPRINTING       = 1u << 2;
inline constexpr uint16_t PFLAG_IN_LOCKER       = 1u << 3;
inline constexpr uint16_t PFLAG_HEAVY_BREATHING = 1u << 4;
inline constexpr uint16_t PFLAG_WALKIE_ACTIVE   = 1u << 5;
inline constexpr uint16_t PFLAG_TALKING         = 1u << 6;
inline constexpr uint16_t PFLAG_EXHAUSTED       = 1u << 7;

// NetDualConsoleState flag bits
inline constexpr uint8_t CFLAG_IS_EXIT     = 1u << 0;
inline constexpr uint8_t CFLAG_UNLOCKED    = 1u << 1;
inline constexpr uint8_t CFLAG_A_ACTIVE    = 1u << 2;
inline constexpr uint8_t CFLAG_B_ACTIVE    = 1u << 3;
inline constexpr uint8_t CFLAG_SOLO_ACTIVE = 1u << 4;

// NetGlowstickState flag bits
inline constexpr uint8_t GFLAG_SETTLED    = 1u << 0;
inline constexpr uint8_t GFLAG_FAKE_MIMIC = 1u << 1;
inline constexpr uint8_t GFLAG_DECOY      = 1u << 2; // thrown noise decoy
inline constexpr uint8_t GFLAG_FLASHBANG  = 1u << 3; // thrown flashbang

// NetDoorState::state high bit: door jammed by a random event
inline constexpr uint8_t DOOR_STATE_JAMMED_BIT = 0x80u;

// NetMonsterState flag bits
inline constexpr uint8_t MFLAG_ACTIVE           = 1u << 0;
inline constexpr uint8_t MFLAG_MIMIC_DISGUISED  = 1u << 1;
inline constexpr uint8_t MFLAG_MIMIC_FLASHLIGHT = 1u << 2;

// NetVoicePacket flag bits
inline constexpr uint8_t VFLAG_WALKIE_TALKIE  = 1u << 0;
inline constexpr uint8_t VFLAG_CLIP_CANDIDATE = 1u << 1;

struct NetHello {
    uint64_t clientNonce = 0;
    std::string callsign;
    // 0 = fresh connect; >0 = resume, incremented once per reconnect cycle (not per retransmit).
    uint32_t resumeAttempt = 0;
};

struct NetWelcome {
    uint8_t assignedPlayerId = 1;
    uint8_t difficulty = 1;
    uint8_t challengeMode = 1; // 0=Easy, 1=Normal, 2=Nightmare
    uint64_t seed = 0;
    std::string hostCallsign;
};

struct NetClientInput {
    uint32_t seq = 0;
    float forward = 0.0f;
    float right = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float predX = 0.0f;
    float predY = 0.0f;
    float predZ = 0.0f;
    float voiceLevel = 0.0f;
    uint16_t flags = 0;
};

struct NetPlayerState {
    uint8_t playerId = 0;
    uint8_t lifeState = 0;
    uint16_t flags = 0;
    float posX = 0.0f;
    float posY = 0.0f;
    float posZ = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float eyeHeight = 1.65f;
    float battery = 100.0f;
    float stamina = 100.0f;
    float flashlightFlicker = 1.0f;
    float downedTimer = 0.0f;
    float reviveProgress = 0.0f;
    float fearLevel = 0.0f;
    int16_t glowsticks = 0;
    int16_t activeLockerId = -1;
    uint8_t decoys = 0;
    uint8_t flashbangs = 0;
};

struct NetDoorState {
    int16_t id = -1;
    uint8_t state = 0;
    float openAmount = 0.0f;
    float forceProgress = 0.0f;
};

struct NetDualConsoleState {
    int16_t id = -1;
    uint8_t flags = 0;
    float syncTimer = 0.0f;
    float soloProgress = 0.0f;
};

struct NetGlowstickState {
    uint16_t id = 0;
    uint8_t flags = 0;
    float posX = 0.0f;
    float posY = 0.0f;
    float posZ = 0.0f;
    float r = 0.2f;
    float g = 1.0f;
    float b = 0.55f;
    float age = 0.0f;
};

struct NetMonsterState {
    int16_t id = -1;
    uint8_t type = 0;
    uint8_t state = 0;
    uint8_t flags = 0;
    float posX = 0.0f;
    float posY = 0.0f;
    float posZ = 0.0f;
    float yaw = 0.0f;
    float animPhase = 0.0f;
    float alertIntensity = 0.0f;
    float headTwitch = 0.0f;
    float mimicRevealProgress = 0.0f;
};

struct NetWorldSnapshot {
    uint32_t tick = 0;
    uint64_t seed = 0;
    uint8_t difficulty = 1;
    uint8_t challengeMode = 1;
    uint8_t gameState = 0;
    uint8_t coresCollected = 0;
    uint8_t coresRequired = 6;
    uint8_t exitUnlocked = 0;
    float exitOpenAmount = 0.0f;
    float elapsedTime = 0.0f;
    NetPlayerState players[2]{};
    std::vector<NetDoorState> doors;
    std::vector<NetDualConsoleState> dualConsoles;
    std::vector<uint8_t> pickupCollectedBits;
    std::vector<NetGlowstickState> glowsticks;
    std::vector<NetMonsterState> monsters;
    // Random event (RandomEventType, SectorId, seconds left, siren position)
    uint8_t eventType = 0;
    uint8_t eventSector = 0;
    float eventRemaining = 0.0f;
    float eventX = 0.0f;
    float eventZ = 0.0f;
};

enum class NetReliableEventType : uint8_t {
    StartRun = 1,
    LobbyConfigSync,
    RadioPing,
    MimicFakePing,
    MimicVoiceReplay,
    PlayerDowned,
    PlayerRevived,
    PlayerDied,
    CoreCollected,
    VaultOpened,
    ExitUnlocked,
    JumpscareTrigger,
    GameEnded,
    ReturnToLobby,
    Disconnect
};

struct NetReliableEvent {
    uint32_t seq = 0;
    NetReliableEventType type = NetReliableEventType::StartRun;
    uint8_t actorId = 0;
    uint8_t subType = 0;
    uint8_t modeParam = 1;
    int16_t targetId = -1;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint64_t param64 = 0;
    std::string text;
};

struct NetReliableAck {
    uint32_t ackSeq = 0;
    uint32_t ackBitmask = 0;
};

struct NetVoicePacket {
    uint32_t seq = 0;
    uint8_t senderId = 0;
    uint8_t flags = 0;
    float rmsLevel = 0.0f;
    std::vector<uint8_t> opusData;
};

struct NetPing {
    uint32_t seq = 0;
    uint64_t timestampUs = 0;
};

struct NetPong {
    uint32_t seq = 0;
    uint64_t echoedTimestampUs = 0;
};

struct NetLanBeacon {
    uint16_t gamePort = DEFAULT_COOP_PORT;
    uint8_t difficulty = 1;
    uint8_t challengeMode = 1;
    uint64_t seed = 0;
    std::string hostName;
    uint8_t playerCount = 0;
    uint8_t maxPlayers = 2;
    bool inMatch = false;
};

struct NetLobbySlot {
    bool occupied = false;
    bool ready = false;
    float rttMs = 0.0f;
    std::string callsign;
};

struct NetLobbyState {
    uint8_t difficulty = 1;
    uint8_t challengeMode = 1;
    uint64_t seed = 1337;
    bool inMatch = false;
    bool autoRandomSeed = true;
    std::string serverName;
    NetLobbySlot slots[2]{};
};

enum class NetLobbyActionType : uint8_t {
    ToggleReady = 1,
    SetConfig = 2,
    RequestStart = 3,
    RequestReturnToLobby = 4
};

struct NetLobbyAction {
    NetLobbyActionType type = NetLobbyActionType::ToggleReady;
    uint8_t difficulty = 1;
    uint8_t challengeMode = 1;
    uint64_t seed = 1337;
    bool autoRandomSeed = false;
};

// Bounds-checked Little-Endian binary writer.
class ByteWriter {
public:
    explicit ByteWriter(size_t maxCapacity = MAX_UDP_BUFFER_SIZE);

    void reserve(size_t bytes);
    bool ok() const noexcept { return ok_; }
    size_t size() const noexcept { return buf_.size(); }
    const uint8_t* data() const noexcept { return buf_.data(); }
    const std::vector<uint8_t>& bytes() const noexcept { return buf_; }
    std::vector<uint8_t> takeBytes();

    void writeU8(uint8_t v);
    void writeI8(int8_t v);
    void writeU16(uint16_t v);
    void writeI16(int16_t v);
    void writeU32(uint32_t v);
    void writeI32(int32_t v);
    void writeU64(uint64_t v);
    void writeFloat(float v);
    void writeNormU8(float v);
    void writeScaledU16(float v, float scale);
    void writeScaledI16(float v, float scale);
    void writeString(const std::string& s, size_t maxLen = 128);
    void writeBytes(const uint8_t* ptr, size_t len);

private:
    bool ensureSpace(size_t extra);

    std::vector<uint8_t> buf_;
    size_t maxCapacity_ = MAX_UDP_BUFFER_SIZE;
    bool ok_ = true;
};

// Bounds-checked Little-Endian binary reader. Never throws or reads past end.
class ByteReader {
public:
    ByteReader(const uint8_t* data, size_t len) noexcept;

    bool ok() const noexcept { return ok_; }
    size_t offset() const noexcept { return pos_; }
    size_t remaining() const noexcept { return (pos_ <= len_) ? (len_ - pos_) : 0; }

    uint8_t readU8();
    int8_t readI8();
    uint16_t readU16();
    int16_t readI16();
    uint32_t readU32();
    int32_t readI32();
    uint64_t readU64();
    float readFloat();
    float readNormU8();
    float readScaledU16(float invScale);
    float readScaledI16(float invScale);
    std::string readString(size_t maxLen = 128);
    bool readBytes(uint8_t* dst, size_t len);

private:
    bool require(size_t count) noexcept;

    const uint8_t* data_ = nullptr;
    size_t len_ = 0;
    size_t pos_ = 0;
    bool ok_ = true;
};

// Packet header helpers (6 bytes: uint32 magic + uint8 version + uint8 type).
void writePacketHeader(ByteWriter& writer, PacketType type);
bool readPacketHeader(ByteReader& reader, PacketType& outType);

// Full-packet serialization (includes header).
std::vector<uint8_t> serializeHello(const NetHello& msg);
std::vector<uint8_t> serializeWelcome(const NetWelcome& msg);
std::vector<uint8_t> serializeClientInput(const NetClientInput& msg);
std::vector<uint8_t> serializeWorldSnapshot(const NetWorldSnapshot& msg);
std::vector<uint8_t> serializeReliableEvent(const NetReliableEvent& msg);
std::vector<uint8_t> serializeReliableAck(const NetReliableAck& msg);
std::vector<uint8_t> serializeVoicePacket(const NetVoicePacket& msg);
std::vector<uint8_t> serializePing(const NetPing& msg);
std::vector<uint8_t> serializePong(const NetPong& msg);
std::vector<uint8_t> serializeLanBeacon(const NetLanBeacon& msg);
std::vector<uint8_t> serializeLobbyState(const NetLobbyState& msg);
std::vector<uint8_t> serializeLobbyAction(const NetLobbyAction& msg);

// Payload deserialization (expects header already consumed by readPacketHeader).
bool deserializeHelloPayload(ByteReader& reader, NetHello& out);
bool deserializeWelcomePayload(ByteReader& reader, NetWelcome& out);
bool deserializeClientInputPayload(ByteReader& reader, NetClientInput& out);
bool deserializeWorldSnapshotPayload(ByteReader& reader, NetWorldSnapshot& out);
bool deserializeReliableEventPayload(ByteReader& reader, NetReliableEvent& out);
bool deserializeReliableAckPayload(ByteReader& reader, NetReliableAck& out);
bool deserializeVoicePacketPayload(ByteReader& reader, NetVoicePacket& out);
bool deserializePingPayload(ByteReader& reader, NetPing& out);
bool deserializePongPayload(ByteReader& reader, NetPong& out);
bool deserializeLanBeaconPayload(ByteReader& reader, NetLanBeacon& out);
bool deserializeLobbyStatePayload(ByteReader& reader, NetLobbyState& out);
bool deserializeLobbyActionPayload(ByteReader& reader, NetLobbyAction& out);

// Full-packet deserialization (validates header, version, PacketType, and payload).
bool deserializeHello(const uint8_t* data, size_t len, NetHello& out);
bool deserializeWelcome(const uint8_t* data, size_t len, NetWelcome& out);
bool deserializeClientInput(const uint8_t* data, size_t len, NetClientInput& out);
bool deserializeWorldSnapshot(const uint8_t* data, size_t len, NetWorldSnapshot& out);
bool deserializeReliableEvent(const uint8_t* data, size_t len, NetReliableEvent& out);
bool deserializeReliableAck(const uint8_t* data, size_t len, NetReliableAck& out);
bool deserializeVoicePacket(const uint8_t* data, size_t len, NetVoicePacket& out);
bool deserializePing(const uint8_t* data, size_t len, NetPing& out);
bool deserializePong(const uint8_t* data, size_t len, NetPong& out);
bool deserializeLanBeacon(const uint8_t* data, size_t len, NetLanBeacon& out);
bool deserializeLobbyState(const uint8_t* data, size_t len, NetLobbyState& out);
bool deserializeLobbyAction(const uint8_t* data, size_t len, NetLobbyAction& out);

} // namespace horror
