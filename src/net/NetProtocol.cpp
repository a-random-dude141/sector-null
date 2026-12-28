#include "net/NetProtocol.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace horror {

namespace {

constexpr size_t MAX_DOORS_IN_SNAPSHOT = 512;
constexpr size_t MAX_DUAL_CONSOLES_IN_SNAPSHOT = 32;
constexpr size_t MAX_PICKUP_BYTES_IN_SNAPSHOT = 256;
constexpr size_t MAX_GLOWSTICKS_IN_SNAPSHOT = 512;
constexpr size_t MAX_MONSTERS_IN_SNAPSHOT = 64;
constexpr size_t NET_GLOWSTICK_BYTES = 14;
constexpr size_t NET_MONSTER_BYTES = 29;
constexpr size_t MAX_OPUS_BYTES_IN_VOICE = 512;
constexpr size_t MAX_CALLSIGN_LEN = 64;
constexpr size_t MAX_EVENT_TEXT_LEN = 256;

constexpr float GLOWSTICK_POS_SCALE = 100.0f;       // +/-327.67m at 1cm precision
constexpr float GLOWSTICK_POS_INV_SCALE = 0.01f;
constexpr float GLOWSTICK_AGE_SCALE = 20.0f;        // 0..3276.75s at 50ms precision
constexpr float GLOWSTICK_AGE_INV_SCALE = 0.05f;
constexpr float CONSOLE_TIMER_SCALE = 1000.0f;      // 0..65.535s at 1ms precision
constexpr float CONSOLE_TIMER_INV_SCALE = 0.001f;
constexpr float HEAD_TWITCH_SCALE = 1000.0f;        // +/-32.767 rad at 1mrad precision
constexpr float HEAD_TWITCH_INV_SCALE = 0.001f;

bool isValidPacketType(uint8_t raw) noexcept {
    return raw >= static_cast<uint8_t>(PacketType::Hello) &&
           raw <= static_cast<uint8_t>(PacketType::LobbyAction);
}

bool isValidReliableEventType(uint8_t raw) noexcept {
    return raw >= static_cast<uint8_t>(NetReliableEventType::StartRun) &&
           raw <= static_cast<uint8_t>(NetReliableEventType::Disconnect);
}

bool isValidLobbyActionType(uint8_t raw) noexcept {
    return raw >= static_cast<uint8_t>(NetLobbyActionType::ToggleReady) &&
           raw <= static_cast<uint8_t>(NetLobbyActionType::RequestReturnToLobby);
}

float sanitizeFinite(float v) noexcept {
    return std::isfinite(v) ? v : 0.0f;
}

void writePlayerState(ByteWriter& w, const NetPlayerState& p) {
    w.writeU8(p.playerId);
    w.writeU8(p.lifeState);
    w.writeU16(p.flags);
    w.writeFloat(p.posX);
    w.writeFloat(p.posY);
    w.writeFloat(p.posZ);
    w.writeFloat(p.yaw);
    w.writeFloat(p.pitch);
    w.writeFloat(p.eyeHeight);
    w.writeFloat(p.battery);
    w.writeFloat(p.stamina);
    w.writeFloat(p.flashlightFlicker);
    w.writeFloat(p.downedTimer);
    w.writeFloat(p.reviveProgress);
    w.writeFloat(p.fearLevel);
    w.writeI16(p.glowsticks);
    w.writeI16(p.activeLockerId);
    w.writeU8(p.decoys);
    w.writeU8(p.flashbangs);
}

bool readPlayerState(ByteReader& r, NetPlayerState& p) {
    p.playerId = r.readU8();
    p.lifeState = r.readU8();
    p.flags = r.readU16();
    p.posX = r.readFloat();
    p.posY = r.readFloat();
    p.posZ = r.readFloat();
    p.yaw = r.readFloat();
    p.pitch = r.readFloat();
    p.eyeHeight = r.readFloat();
    p.battery = r.readFloat();
    p.stamina = r.readFloat();
    p.flashlightFlicker = r.readFloat();
    p.downedTimer = r.readFloat();
    p.reviveProgress = r.readFloat();
    p.fearLevel = r.readFloat();
    p.glowsticks = r.readI16();
    p.activeLockerId = r.readI16();
    p.decoys = r.readU8();
    p.flashbangs = r.readU8();
    return r.ok();
}

} // namespace

// --- ByteWriter ---

ByteWriter::ByteWriter(size_t maxCapacity)
    : maxCapacity_(maxCapacity) {}

void ByteWriter::reserve(size_t bytes) {
    buf_.reserve(std::min(bytes, maxCapacity_));
}

std::vector<uint8_t> ByteWriter::takeBytes() {
    if (!ok_) {
        buf_.clear();
    }
    return std::move(buf_);
}

bool ByteWriter::ensureSpace(size_t extra) {
    if (!ok_) {
        return false;
    }
    if (extra > maxCapacity_ || buf_.size() > maxCapacity_ - extra) {
        ok_ = false;
        return false;
    }
    return true;
}

void ByteWriter::writeU8(uint8_t v) {
    if (!ensureSpace(1)) return;
    buf_.push_back(v);
}

void ByteWriter::writeI8(int8_t v) {
    writeU8(static_cast<uint8_t>(v));
}

void ByteWriter::writeU16(uint16_t v) {
    if (!ensureSpace(2)) return;
    buf_.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf_.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void ByteWriter::writeI16(int16_t v) {
    writeU16(static_cast<uint16_t>(v));
}

void ByteWriter::writeU32(uint32_t v) {
    if (!ensureSpace(4)) return;
    buf_.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf_.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf_.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf_.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void ByteWriter::writeI32(int32_t v) {
    writeU32(static_cast<uint32_t>(v));
}

void ByteWriter::writeU64(uint64_t v) {
    if (!ensureSpace(8)) return;
    for (int i = 0; i < 8; ++i) {
        buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

void ByteWriter::writeFloat(float v) {
    const float clean = sanitizeFinite(v);
    writeU32(std::bit_cast<uint32_t>(clean));
}

void ByteWriter::writeNormU8(float v) {
    const float clamped = std::clamp(sanitizeFinite(v), 0.0f, 1.0f);
    writeU8(static_cast<uint8_t>(std::lround(clamped * 255.0f)));
}

void ByteWriter::writeScaledU16(float v, float scale) {
    const float scaled = sanitizeFinite(v) * scale;
    const float clamped = std::clamp(scaled, 0.0f, 65535.0f);
    writeU16(static_cast<uint16_t>(std::lround(clamped)));
}

void ByteWriter::writeScaledI16(float v, float scale) {
    const float scaled = sanitizeFinite(v) * scale;
    const float clamped = std::clamp(scaled, -32767.0f, 32767.0f);
    writeI16(static_cast<int16_t>(std::lround(clamped)));
}

void ByteWriter::writeString(const std::string& s, size_t maxLen) {
    const size_t clampedLen = std::min(s.size(), std::min(maxLen, static_cast<size_t>(65535u)));
    writeU16(static_cast<uint16_t>(clampedLen));
    if (clampedLen > 0) {
        writeBytes(reinterpret_cast<const uint8_t*>(s.data()), clampedLen);
    }
}

void ByteWriter::writeBytes(const uint8_t* ptr, size_t len) {
    if (len == 0) return;
    if (ptr == nullptr || !ensureSpace(len)) {
        ok_ = false;
        return;
    }
    buf_.insert(buf_.end(), ptr, ptr + len);
}

// --- ByteReader ---

ByteReader::ByteReader(const uint8_t* data, size_t len) noexcept
    : data_(data), len_(len), pos_(0), ok_(data != nullptr || len == 0) {}

bool ByteReader::require(size_t count) noexcept {
    if (!ok_ || count > remaining()) {
        ok_ = false;
        return false;
    }
    return true;
}

uint8_t ByteReader::readU8() {
    if (!require(1)) return 0;
    return data_[pos_++];
}

int8_t ByteReader::readI8() {
    return static_cast<int8_t>(readU8());
}

uint16_t ByteReader::readU16() {
    if (!require(2)) return 0;
    const uint16_t v = static_cast<uint16_t>(data_[pos_]) |
                       (static_cast<uint16_t>(data_[pos_ + 1]) << 8);
    pos_ += 2;
    return v;
}

int16_t ByteReader::readI16() {
    return static_cast<int16_t>(readU16());
}

uint32_t ByteReader::readU32() {
    if (!require(4)) return 0;
    const uint32_t v = static_cast<uint32_t>(data_[pos_]) |
                       (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
                       (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
                       (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
    pos_ += 4;
    return v;
}

int32_t ByteReader::readI32() {
    return static_cast<int32_t>(readU32());
}

uint64_t ByteReader::readU64() {
    if (!require(8)) return 0;
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(data_[pos_ + static_cast<size_t>(i)]) << (i * 8);
    }
    pos_ += 8;
    return v;
}

float ByteReader::readFloat() {
    const uint32_t bits = readU32();
    if (!ok_) return 0.0f;
    const float v = std::bit_cast<float>(bits);
    return sanitizeFinite(v);
}

float ByteReader::readNormU8() {
    return static_cast<float>(readU8()) / 255.0f;
}

float ByteReader::readScaledU16(float invScale) {
    return static_cast<float>(readU16()) * invScale;
}

float ByteReader::readScaledI16(float invScale) {
    return static_cast<float>(readI16()) * invScale;
}

std::string ByteReader::readString(size_t maxLen) {
    const uint16_t len = readU16();
    if (!ok_) return {};
    if (static_cast<size_t>(len) > maxLen || !require(len)) {
        ok_ = false;
        return {};
    }
    std::string out(reinterpret_cast<const char*>(data_ + pos_), len);
    pos_ += len;
    return out;
}

bool ByteReader::readBytes(uint8_t* dst, size_t len) {
    if (len == 0) return ok_;
    if (dst == nullptr || !require(len)) {
        ok_ = false;
        return false;
    }
    std::memcpy(dst, data_ + pos_, len);
    pos_ += len;
    return true;
}

// --- Packet Header ---

void writePacketHeader(ByteWriter& writer, PacketType type) {
    writer.writeU32(NET_PROTOCOL_MAGIC);
    writer.writeU8(NET_PROTOCOL_VERSION);
    writer.writeU8(static_cast<uint8_t>(type));
}

bool readPacketHeader(ByteReader& reader, PacketType& outType) {
    const uint32_t magic = reader.readU32();
    const uint8_t version = reader.readU8();
    const uint8_t rawType = reader.readU8();
    if (!reader.ok()) {
        return false;
    }
    if (magic != NET_PROTOCOL_MAGIC || version != NET_PROTOCOL_VERSION || !isValidPacketType(rawType)) {
        return false;
    }
    outType = static_cast<PacketType>(rawType);
    return true;
}

// --- Serialization ---

std::vector<uint8_t> serializeHello(const NetHello& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(64);
    writePacketHeader(w, PacketType::Hello);
    w.writeU64(msg.clientNonce);
    w.writeString(msg.callsign, MAX_CALLSIGN_LEN);
    w.writeU32(msg.resumeAttempt);
    return w.takeBytes();
}

std::vector<uint8_t> serializeWelcome(const NetWelcome& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(64);
    writePacketHeader(w, PacketType::Welcome);
    w.writeU8(msg.assignedPlayerId);
    w.writeU8(msg.difficulty);
    w.writeU8(msg.challengeMode);
    w.writeU64(msg.seed);
    w.writeString(msg.hostCallsign, MAX_CALLSIGN_LEN);
    return w.takeBytes();
}

std::vector<uint8_t> serializeClientInput(const NetClientInput& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(64);
    writePacketHeader(w, PacketType::ClientInput);
    w.writeU32(msg.seq);
    w.writeFloat(msg.forward);
    w.writeFloat(msg.right);
    w.writeFloat(msg.yaw);
    w.writeFloat(msg.pitch);
    w.writeFloat(msg.predX);
    w.writeFloat(msg.predY);
    w.writeFloat(msg.predZ);
    w.writeFloat(msg.voiceLevel);
    w.writeU16(msg.flags);
    return w.takeBytes();
}

std::vector<uint8_t> serializeWorldSnapshot(const NetWorldSnapshot& msg) {
    ByteWriter w(MAX_UDP_BUFFER_SIZE);
    w.reserve(1024);
    writePacketHeader(w, PacketType::WorldSnapshot);

    w.writeU32(msg.tick);
    w.writeU64(msg.seed);
    w.writeU8(msg.difficulty);
    w.writeU8(msg.challengeMode);
    w.writeU8(msg.gameState);
    w.writeU8(msg.coresCollected);
    w.writeU8(msg.coresRequired);
    w.writeU8(msg.exitUnlocked);
    w.writeNormU8(msg.exitOpenAmount);
    w.writeFloat(msg.elapsedTime);

    writePlayerState(w, msg.players[0]);
    writePlayerState(w, msg.players[1]);

    w.writeU8(msg.eventType);
    w.writeU8(msg.eventSector);
    w.writeScaledU16(msg.eventRemaining, CONSOLE_TIMER_SCALE);
    w.writeScaledI16(msg.eventX, GLOWSTICK_POS_SCALE);
    w.writeScaledI16(msg.eventZ, GLOWSTICK_POS_SCALE);

    const size_t doorCount = std::min(msg.doors.size(), MAX_DOORS_IN_SNAPSHOT);
    w.writeU16(static_cast<uint16_t>(doorCount));
    for (size_t i = 0; i < doorCount; ++i) {
        const NetDoorState& d = msg.doors[i];
        w.writeI16(d.id);
        w.writeU8(d.state);
        w.writeNormU8(d.openAmount);
        w.writeNormU8(d.forceProgress);
    }

    const size_t consoleCount = std::min(msg.dualConsoles.size(), MAX_DUAL_CONSOLES_IN_SNAPSHOT);
    w.writeU16(static_cast<uint16_t>(consoleCount));
    for (size_t i = 0; i < consoleCount; ++i) {
        const NetDualConsoleState& c = msg.dualConsoles[i];
        w.writeI16(c.id);
        w.writeU8(c.flags);
        w.writeScaledU16(c.syncTimer, CONSOLE_TIMER_SCALE);
        w.writeNormU8(c.soloProgress);
    }

    const size_t pickupByteCount = std::min(msg.pickupCollectedBits.size(), MAX_PICKUP_BYTES_IN_SNAPSHOT);
    w.writeU16(static_cast<uint16_t>(pickupByteCount));
    if (pickupByteCount > 0) {
        w.writeBytes(msg.pickupCollectedBits.data(), pickupByteCount);
    }

    // Keep the packet within MAX_PACKET_SIZE: drop the oldest plain glowsticks first.
    const size_t monsterBytes =
        2 + std::min(msg.monsters.size(), MAX_MONSTERS_IN_SNAPSHOT) * NET_MONSTER_BYTES;
    const size_t usedBytes = w.size() + 2 + monsterBytes;
    const size_t glowBudget =
        (usedBytes < MAX_PACKET_SIZE) ? (MAX_PACKET_SIZE - usedBytes) / NET_GLOWSTICK_BYTES : 0;
    const size_t totalGlows = std::min(msg.glowsticks.size(), MAX_GLOWSTICKS_IN_SNAPSHOT);
    const size_t glowCount = std::min(totalGlows, glowBudget);
    size_t toDrop = totalGlows - glowCount;
    w.writeU16(static_cast<uint16_t>(glowCount));
    for (size_t i = 0, written = 0; i < totalGlows && written < glowCount; ++i) {
        const NetGlowstickState& g = msg.glowsticks[i];
        if (toDrop > 0 && (g.flags & (GFLAG_DECOY | GFLAG_FLASHBANG)) == 0u) {
            --toDrop;
            continue;
        }
        ++written;
        w.writeU16(g.id);
        w.writeU8(g.flags);
        w.writeScaledI16(g.posX, GLOWSTICK_POS_SCALE);
        w.writeScaledI16(g.posY, GLOWSTICK_POS_SCALE);
        w.writeScaledI16(g.posZ, GLOWSTICK_POS_SCALE);
        w.writeNormU8(g.r);
        w.writeNormU8(g.g);
        w.writeNormU8(g.b);
        w.writeScaledU16(g.age, GLOWSTICK_AGE_SCALE);
    }

    const size_t monsterCount = std::min(msg.monsters.size(), MAX_MONSTERS_IN_SNAPSHOT);
    w.writeU16(static_cast<uint16_t>(monsterCount));
    for (size_t i = 0; i < monsterCount; ++i) {
        const NetMonsterState& m = msg.monsters[i];
        w.writeI16(m.id);
        w.writeU8(m.type);
        w.writeU8(m.state);
        w.writeU8(m.flags);
        w.writeFloat(m.posX);
        w.writeFloat(m.posY);
        w.writeFloat(m.posZ);
        w.writeFloat(m.yaw);
        w.writeFloat(m.animPhase);
        w.writeNormU8(m.alertIntensity);
        w.writeScaledI16(m.headTwitch, HEAD_TWITCH_SCALE);
        w.writeNormU8(m.mimicRevealProgress);
    }

    return w.takeBytes();
}

std::vector<uint8_t> serializeReliableEvent(const NetReliableEvent& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(64 + msg.text.size());
    writePacketHeader(w, PacketType::ReliableEvent);
    w.writeU32(msg.seq);
    w.writeU8(static_cast<uint8_t>(msg.type));
    w.writeU8(msg.actorId);
    w.writeU8(msg.subType);
    w.writeU8(msg.modeParam);
    w.writeI16(msg.targetId);
    w.writeFloat(msg.x);
    w.writeFloat(msg.y);
    w.writeFloat(msg.z);
    w.writeU64(msg.param64);
    w.writeString(msg.text, MAX_EVENT_TEXT_LEN);
    return w.takeBytes();
}

std::vector<uint8_t> serializeReliableAck(const NetReliableAck& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(16);
    writePacketHeader(w, PacketType::ReliableAck);
    w.writeU32(msg.ackSeq);
    w.writeU32(msg.ackBitmask);
    return w.takeBytes();
}

std::vector<uint8_t> serializeVoicePacket(const NetVoicePacket& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    const size_t opusLen = std::min(msg.opusData.size(), MAX_OPUS_BYTES_IN_VOICE);
    w.reserve(24 + opusLen);
    writePacketHeader(w, PacketType::Voice);
    w.writeU32(msg.seq);
    w.writeU8(msg.senderId);
    w.writeU8(msg.flags);
    w.writeFloat(msg.rmsLevel);
    w.writeU16(static_cast<uint16_t>(opusLen));
    if (opusLen > 0) {
        w.writeBytes(msg.opusData.data(), opusLen);
    }
    return w.takeBytes();
}

std::vector<uint8_t> serializePing(const NetPing& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(24);
    writePacketHeader(w, PacketType::Ping);
    w.writeU32(msg.seq);
    w.writeU64(msg.timestampUs);
    return w.takeBytes();
}

std::vector<uint8_t> serializePong(const NetPong& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(24);
    writePacketHeader(w, PacketType::Pong);
    w.writeU32(msg.seq);
    w.writeU64(msg.echoedTimestampUs);
    return w.takeBytes();
}

std::vector<uint8_t> serializeLanBeacon(const NetLanBeacon& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(80);
    writePacketHeader(w, PacketType::LanBeacon);
    w.writeU16(msg.gamePort);
    w.writeU8(msg.difficulty);
    w.writeU8(msg.challengeMode);
    w.writeU64(msg.seed);
    w.writeString(msg.hostName, MAX_CALLSIGN_LEN);
    w.writeU8(msg.playerCount);
    w.writeU8(msg.maxPlayers);
    w.writeU8(msg.inMatch ? 1u : 0u);
    return w.takeBytes();
}

std::vector<uint8_t> serializeLobbyState(const NetLobbyState& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(192);
    writePacketHeader(w, PacketType::LobbyState);
    w.writeU8(msg.difficulty);
    w.writeU8(msg.challengeMode);
    w.writeU64(msg.seed);
    const uint8_t flags = (msg.inMatch ? 1u : 0u) | (msg.autoRandomSeed ? 2u : 0u);
    w.writeU8(flags);
    w.writeString(msg.serverName, MAX_CALLSIGN_LEN);
    for (int i = 0; i < 2; ++i) {
        const NetLobbySlot& s = msg.slots[i];
        const uint8_t slotFlags = (s.occupied ? 1u : 0u) | (s.ready ? 2u : 0u);
        w.writeU8(slotFlags);
        w.writeFloat(s.rttMs);
        w.writeString(s.callsign, MAX_CALLSIGN_LEN);
    }
    return w.takeBytes();
}

std::vector<uint8_t> serializeLobbyAction(const NetLobbyAction& msg) {
    ByteWriter w(MAX_PACKET_SIZE);
    w.reserve(32);
    writePacketHeader(w, PacketType::LobbyAction);
    w.writeU8(static_cast<uint8_t>(msg.type));
    w.writeU8(msg.difficulty);
    w.writeU8(msg.challengeMode);
    w.writeU64(msg.seed);
    w.writeU8(msg.autoRandomSeed ? 1u : 0u);
    return w.takeBytes();
}

// --- Payload Deserialization ---

bool deserializeHelloPayload(ByteReader& reader, NetHello& out) {
    out.clientNonce = reader.readU64();
    out.callsign = reader.readString(MAX_CALLSIGN_LEN);
    out.resumeAttempt = reader.readU32();
    return reader.ok();
}

bool deserializeWelcomePayload(ByteReader& reader, NetWelcome& out) {
    out.assignedPlayerId = reader.readU8();
    out.difficulty = reader.readU8();
    out.challengeMode = reader.readU8();
    out.seed = reader.readU64();
    out.hostCallsign = reader.readString(MAX_CALLSIGN_LEN);
    return reader.ok();
}

bool deserializeClientInputPayload(ByteReader& reader, NetClientInput& out) {
    out.seq = reader.readU32();
    out.forward = reader.readFloat();
    out.right = reader.readFloat();
    out.yaw = reader.readFloat();
    out.pitch = reader.readFloat();
    out.predX = reader.readFloat();
    out.predY = reader.readFloat();
    out.predZ = reader.readFloat();
    out.voiceLevel = reader.readFloat();
    out.flags = reader.readU16();
    return reader.ok();
}

bool deserializeWorldSnapshotPayload(ByteReader& reader, NetWorldSnapshot& out) {
    out.tick = reader.readU32();
    out.seed = reader.readU64();
    out.difficulty = reader.readU8();
    out.challengeMode = reader.readU8();
    out.gameState = reader.readU8();
    out.coresCollected = reader.readU8();
    out.coresRequired = reader.readU8();
    out.exitUnlocked = reader.readU8();
    out.exitOpenAmount = reader.readNormU8();
    out.elapsedTime = reader.readFloat();

    if (!readPlayerState(reader, out.players[0]) || !readPlayerState(reader, out.players[1])) {
        return false;
    }

    out.eventType = reader.readU8();
    out.eventSector = reader.readU8();
    out.eventRemaining = reader.readScaledU16(CONSOLE_TIMER_INV_SCALE);
    out.eventX = reader.readScaledI16(GLOWSTICK_POS_INV_SCALE);
    out.eventZ = reader.readScaledI16(GLOWSTICK_POS_INV_SCALE);

    const uint16_t doorCount = reader.readU16();
    if (!reader.ok() || doorCount > MAX_DOORS_IN_SNAPSHOT) {
        return false;
    }
    out.doors.clear();
    out.doors.resize(doorCount);
    for (size_t i = 0; i < doorCount; ++i) {
        NetDoorState& d = out.doors[i];
        d.id = reader.readI16();
        d.state = reader.readU8();
        d.openAmount = reader.readNormU8();
        d.forceProgress = reader.readNormU8();
        if (!reader.ok()) return false;
    }

    const uint16_t consoleCount = reader.readU16();
    if (!reader.ok() || consoleCount > MAX_DUAL_CONSOLES_IN_SNAPSHOT) {
        return false;
    }
    out.dualConsoles.clear();
    out.dualConsoles.resize(consoleCount);
    for (size_t i = 0; i < consoleCount; ++i) {
        NetDualConsoleState& c = out.dualConsoles[i];
        c.id = reader.readI16();
        c.flags = reader.readU8();
        c.syncTimer = reader.readScaledU16(CONSOLE_TIMER_INV_SCALE);
        c.soloProgress = reader.readNormU8();
        if (!reader.ok()) return false;
    }

    const uint16_t pickupByteCount = reader.readU16();
    if (!reader.ok() || pickupByteCount > MAX_PICKUP_BYTES_IN_SNAPSHOT) {
        return false;
    }
    out.pickupCollectedBits.assign(pickupByteCount, 0u);
    if (pickupByteCount > 0 && !reader.readBytes(out.pickupCollectedBits.data(), pickupByteCount)) {
        return false;
    }

    const uint16_t glowCount = reader.readU16();
    if (!reader.ok() || glowCount > MAX_GLOWSTICKS_IN_SNAPSHOT) {
        return false;
    }
    out.glowsticks.clear();
    out.glowsticks.resize(glowCount);
    for (size_t i = 0; i < glowCount; ++i) {
        NetGlowstickState& g = out.glowsticks[i];
        g.id = reader.readU16();
        g.flags = reader.readU8();
        g.posX = reader.readScaledI16(GLOWSTICK_POS_INV_SCALE);
        g.posY = reader.readScaledI16(GLOWSTICK_POS_INV_SCALE);
        g.posZ = reader.readScaledI16(GLOWSTICK_POS_INV_SCALE);
        g.r = reader.readNormU8();
        g.g = reader.readNormU8();
        g.b = reader.readNormU8();
        g.age = reader.readScaledU16(GLOWSTICK_AGE_INV_SCALE);
        if (!reader.ok()) return false;
    }

    const uint16_t monsterCount = reader.readU16();
    if (!reader.ok() || monsterCount > MAX_MONSTERS_IN_SNAPSHOT) {
        return false;
    }
    out.monsters.clear();
    out.monsters.resize(monsterCount);
    for (size_t i = 0; i < monsterCount; ++i) {
        NetMonsterState& m = out.monsters[i];
        m.id = reader.readI16();
        m.type = reader.readU8();
        m.state = reader.readU8();
        m.flags = reader.readU8();
        m.posX = reader.readFloat();
        m.posY = reader.readFloat();
        m.posZ = reader.readFloat();
        m.yaw = reader.readFloat();
        m.animPhase = reader.readFloat();
        m.alertIntensity = reader.readNormU8();
        m.headTwitch = reader.readScaledI16(HEAD_TWITCH_INV_SCALE);
        m.mimicRevealProgress = reader.readNormU8();
        if (!reader.ok()) return false;
    }

    return reader.ok();
}

bool deserializeReliableEventPayload(ByteReader& reader, NetReliableEvent& out) {
    out.seq = reader.readU32();
    const uint8_t rawType = reader.readU8();
    out.actorId = reader.readU8();
    out.subType = reader.readU8();
    out.modeParam = reader.readU8();
    out.targetId = reader.readI16();
    out.x = reader.readFloat();
    out.y = reader.readFloat();
    out.z = reader.readFloat();
    out.param64 = reader.readU64();
    out.text = reader.readString(MAX_EVENT_TEXT_LEN);
    if (!reader.ok() || !isValidReliableEventType(rawType)) {
        return false;
    }
    out.type = static_cast<NetReliableEventType>(rawType);
    return true;
}

bool deserializeReliableAckPayload(ByteReader& reader, NetReliableAck& out) {
    out.ackSeq = reader.readU32();
    out.ackBitmask = reader.readU32();
    return reader.ok();
}

bool deserializeVoicePacketPayload(ByteReader& reader, NetVoicePacket& out) {
    out.seq = reader.readU32();
    out.senderId = reader.readU8();
    out.flags = reader.readU8();
    out.rmsLevel = reader.readFloat();
    const uint16_t opusLen = reader.readU16();
    if (!reader.ok() || opusLen > MAX_OPUS_BYTES_IN_VOICE) {
        return false;
    }
    out.opusData.assign(opusLen, 0u);
    if (opusLen > 0 && !reader.readBytes(out.opusData.data(), opusLen)) {
        return false;
    }
    return reader.ok();
}

bool deserializePingPayload(ByteReader& reader, NetPing& out) {
    out.seq = reader.readU32();
    out.timestampUs = reader.readU64();
    return reader.ok();
}

bool deserializePongPayload(ByteReader& reader, NetPong& out) {
    out.seq = reader.readU32();
    out.echoedTimestampUs = reader.readU64();
    return reader.ok();
}

bool deserializeLanBeaconPayload(ByteReader& reader, NetLanBeacon& out) {
    out.gamePort = reader.readU16();
    out.difficulty = reader.readU8();
    out.challengeMode = reader.readU8();
    out.seed = reader.readU64();
    out.hostName = reader.readString(MAX_CALLSIGN_LEN);
    out.playerCount = reader.readU8();
    out.maxPlayers = reader.readU8();
    out.inMatch = (reader.readU8() != 0u);
    return reader.ok();
}

bool deserializeLobbyStatePayload(ByteReader& reader, NetLobbyState& out) {
    out.difficulty = reader.readU8();
    out.challengeMode = reader.readU8();
    out.seed = reader.readU64();
    const uint8_t flags = reader.readU8();
    out.inMatch = (flags & 1u) != 0u;
    out.autoRandomSeed = (flags & 2u) != 0u;
    out.serverName = reader.readString(MAX_CALLSIGN_LEN);
    for (int i = 0; i < 2; ++i) {
        NetLobbySlot& s = out.slots[i];
        const uint8_t slotFlags = reader.readU8();
        s.occupied = (slotFlags & 1u) != 0u;
        s.ready = (slotFlags & 2u) != 0u;
        s.rttMs = reader.readFloat();
        s.callsign = reader.readString(MAX_CALLSIGN_LEN);
        if (!reader.ok()) {
            return false;
        }
    }
    return reader.ok();
}

bool deserializeLobbyActionPayload(ByteReader& reader, NetLobbyAction& out) {
    const uint8_t rawType = reader.readU8();
    out.difficulty = reader.readU8();
    out.challengeMode = reader.readU8();
    out.seed = reader.readU64();
    out.autoRandomSeed = (reader.readU8() != 0u);
    if (!reader.ok() || !isValidLobbyActionType(rawType)) {
        return false;
    }
    out.type = static_cast<NetLobbyActionType>(rawType);
    return true;
}

// --- Full-Packet Deserialization ---

namespace {

template <typename T, bool (*PayloadFn)(ByteReader&, T&)>
bool deserializePacketWithType(const uint8_t* data, size_t len, PacketType expectedType, T& out) {
    ByteReader r(data, len);
    PacketType type{};
    if (!readPacketHeader(r, type) || type != expectedType) {
        return false;
    }
    return PayloadFn(r, out);
}

} // namespace

bool deserializeHello(const uint8_t* data, size_t len, NetHello& out) {
    return deserializePacketWithType<NetHello, deserializeHelloPayload>(data, len, PacketType::Hello, out);
}

bool deserializeWelcome(const uint8_t* data, size_t len, NetWelcome& out) {
    return deserializePacketWithType<NetWelcome, deserializeWelcomePayload>(data, len, PacketType::Welcome, out);
}

bool deserializeClientInput(const uint8_t* data, size_t len, NetClientInput& out) {
    return deserializePacketWithType<NetClientInput, deserializeClientInputPayload>(data, len, PacketType::ClientInput, out);
}

bool deserializeWorldSnapshot(const uint8_t* data, size_t len, NetWorldSnapshot& out) {
    return deserializePacketWithType<NetWorldSnapshot, deserializeWorldSnapshotPayload>(data, len, PacketType::WorldSnapshot, out);
}

bool deserializeReliableEvent(const uint8_t* data, size_t len, NetReliableEvent& out) {
    return deserializePacketWithType<NetReliableEvent, deserializeReliableEventPayload>(data, len, PacketType::ReliableEvent, out);
}

bool deserializeReliableAck(const uint8_t* data, size_t len, NetReliableAck& out) {
    return deserializePacketWithType<NetReliableAck, deserializeReliableAckPayload>(data, len, PacketType::ReliableAck, out);
}

bool deserializeVoicePacket(const uint8_t* data, size_t len, NetVoicePacket& out) {
    return deserializePacketWithType<NetVoicePacket, deserializeVoicePacketPayload>(data, len, PacketType::Voice, out);
}

bool deserializePing(const uint8_t* data, size_t len, NetPing& out) {
    return deserializePacketWithType<NetPing, deserializePingPayload>(data, len, PacketType::Ping, out);
}

bool deserializePong(const uint8_t* data, size_t len, NetPong& out) {
    return deserializePacketWithType<NetPong, deserializePongPayload>(data, len, PacketType::Pong, out);
}

bool deserializeLanBeacon(const uint8_t* data, size_t len, NetLanBeacon& out) {
    return deserializePacketWithType<NetLanBeacon, deserializeLanBeaconPayload>(data, len, PacketType::LanBeacon, out);
}

bool deserializeLobbyState(const uint8_t* data, size_t len, NetLobbyState& out) {
    return deserializePacketWithType<NetLobbyState, deserializeLobbyStatePayload>(data, len, PacketType::LobbyState, out);
}

bool deserializeLobbyAction(const uint8_t* data, size_t len, NetLobbyAction& out) {
    return deserializePacketWithType<NetLobbyAction, deserializeLobbyActionPayload>(data, len, PacketType::LobbyAction, out);
}

} // namespace horror
