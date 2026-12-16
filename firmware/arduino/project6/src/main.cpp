#include <Arduino.h>
#include <ArduinoJson.h>
#include <driver/rmt_tx.h>
#include <esp_err.h>

namespace {
constexpr gpio_num_t RELAY_PIN = GPIO_NUM_7;
constexpr gpio_num_t PIXEL_PIN = GPIO_NUM_8;
constexpr size_t PIXEL_COUNT = 8;
constexpr uint32_t RMT_RES_HZ = 20000000;
constexpr size_t MAX_RPC_FRAME = 1024;
constexpr bool RELAY_ACTIVE_HIGH = true;  // confirm on your module

rmt_channel_handle_t pixel_chan = nullptr;
rmt_encoder_handle_t pixel_enc = nullptr;
uint8_t pixel_grb[PIXEL_COUNT * 3];
bool g_relay_on = false;

struct RpcId { bool is_int; long long number; const char* text; };
struct DedupEntry { char key[44]; char reply[384]; bool used; };
DedupEntry dedup[8];
uint8_t dedup_next = 0;

const char* TOOLS_ARRAY =
    R"json([{"name":"self.bench_indicator.set_relay","description":"Set the low-voltage bench relay to an explicit state.","inputSchema":{"type":"object","properties":{"enabled":{"type":"boolean"}},"required":["enabled"],"additionalProperties":false}},{"name":"self.bench_indicator.set_pixels","description":"Set the bounded WS2812B strip color and brightness.","inputSchema":{"type":"object","properties":{"red":{"type":"integer","minimum":0,"maximum":255},"green":{"type":"integer","minimum":0,"maximum":255},"blue":{"type":"integer","minimum":0,"maximum":255},"brightness":{"type":"integer","minimum":0,"maximum":255}},"required":["red","green","blue","brightness"],"additionalProperties":false}}])json";

int relay_level(bool on) {
  return RELAY_ACTIVE_HIGH ? (on ? HIGH : LOW) : (on ? LOW : HIGH);
}

void relay_init() {
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, relay_level(false));
}

void relay_apply(bool on) {
  g_relay_on = on;
  digitalWrite(RELAY_PIN, relay_level(on));
}

bool pixels_init() {
  rmt_tx_channel_config_t ch = {};
  ch.gpio_num = PIXEL_PIN;
  ch.clk_src = RMT_CLK_SRC_DEFAULT;
  ch.resolution_hz = RMT_RES_HZ;
  ch.mem_block_symbols = 64;
  ch.trans_queue_depth = 4;
  if (rmt_new_tx_channel(&ch, &pixel_chan) != ESP_OK) return false;
  rmt_bytes_encoder_config_t enc = {};
  enc.bit0.level0 = 1; enc.bit0.duration0 = 8;   // 0.40 us
  enc.bit0.level1 = 0; enc.bit0.duration1 = 17;  // 0.85 us
  enc.bit1.level0 = 1; enc.bit1.duration0 = 16;  // 0.80 us
  enc.bit1.level1 = 0; enc.bit1.duration1 = 9;   // 0.45 us
  enc.flags.msb_first = 1;
  if (rmt_new_bytes_encoder(&enc, &pixel_enc) != ESP_OK) return false;
  return rmt_enable(pixel_chan) == ESP_OK;
}

bool pixels_apply(uint8_t r, uint8_t g, uint8_t b, uint8_t brightness) {
  const uint8_t sr = static_cast<uint8_t>((uint16_t(r) * brightness + 127) / 255);
  const uint8_t sg = static_cast<uint8_t>((uint16_t(g) * brightness + 127) / 255);
  const uint8_t sb = static_cast<uint8_t>((uint16_t(b) * brightness + 127) / 255);
  for (size_t i = 0; i < PIXEL_COUNT; ++i) {
    pixel_grb[i * 3 + 0] = sg;
    pixel_grb[i * 3 + 1] = sr;
    pixel_grb[i * 3 + 2] = sb;
  }
  rmt_transmit_config_t tx = {};
  tx.loop_count = 0;
  if (rmt_transmit(pixel_chan, pixel_enc, pixel_grb, sizeof(pixel_grb), &tx) != ESP_OK) return false;
  if (rmt_tx_wait_all_done(pixel_chan, 100) != ESP_OK) return false;
  delay(1);
  return true;
}

void clear_session() {
  memset(dedup, 0, sizeof(dedup));
  dedup_next = 0;
  relay_apply(false);
  pixels_apply(0, 0, 0, 0);
}

String rpc_error(const RpcId& id, int code, const char* message) {
  JsonDocument out;
  out["jsonrpc"] = "2.0";
  if (id.is_int) out["id"] = id.number; else if (id.text) out["id"] = id.text;
  JsonObject err = out["error"].to<JsonObject>();
  err["code"] = code;
  err["message"] = message;
  String s;
  serializeJson(out, s);
  return s;
}

String tool_result(const RpcId& id, bool is_error, const char* text) {
  JsonDocument out;
  out["jsonrpc"] = "2.0";
  if (id.is_int) out["id"] = id.number; else if (id.text) out["id"] = id.text;
  JsonObject result = out["result"].to<JsonObject>();
  JsonObject item = result["content"].to<JsonArray>().add<JsonObject>();
  item["type"] = "text";
  item["text"] = text;
  result["isError"] = is_error;
  String s;
  serializeJson(out, s);
  return s;
}

bool valid_id_text(const char* s) {
  if (!s) return false;
  const size_t len = strlen(s);
  if (len == 0 || len > 32) return false;
  for (size_t i = 0; i < len; ++i) {
    const char c = s[i];
    if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) return false;
  }
  return true;
}

bool valid_relay_args(JsonObjectConst a, bool& enabled) {
  if (a.size() != 1 || !a["enabled"].is<bool>()) return false;
  enabled = a["enabled"].as<bool>();
  return true;
}

bool valid_pixel_args(JsonObjectConst a, uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& br) {
  const char* keys[4] = {"red", "green", "blue", "brightness"};
  if (a.size() != 4) return false;
  uint8_t out[4] = {};
  for (int i = 0; i < 4; ++i) {
    if (!a[keys[i]].is<long>()) return false;
    const long v = a[keys[i]].as<long>();
    if (v < 0 || v > 255) return false;
    out[i] = static_cast<uint8_t>(v);
  }
  r = out[0]; g = out[1]; b = out[2]; br = out[3];
  return true;
}

String handle_rpc(const char* frame) {
  if (frame == nullptr || strlen(frame) > MAX_RPC_FRAME) return "";
  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, frame, DeserializationOption::NestingLimit(8));
  if (err) return rpc_error({true, 0, nullptr}, -32700, "parse error");
  const RpcId id = {doc["id"].is<long long>(), doc["id"].as<long long>(),
                    doc["id"].is<const char*>() ? doc["id"].as<const char*>() : nullptr};
  const char* version = doc["jsonrpc"] | "";
  if (strcmp(version, "2.0") != 0 || !doc["method"].is<const char*>()) {
    return id.is_int || id.text ? rpc_error(id, -32600, "invalid request") : "";
  }
  const char* method = doc["method"];
  if (strncmp(method, "notifications/", 14) == 0 || (!id.is_int && !id.text)) return "";
  if (!id.is_int && !valid_id_text(id.text)) return rpc_error(id, -32600, "invalid id");
  if (strcmp(method, "initialize") == 0) {
    JsonDocument out;
    out["jsonrpc"] = "2.0";
    if (id.is_int) out["id"] = id.number; else out["id"] = id.text;
    JsonObject r = out["result"].to<JsonObject>();
    r["protocolVersion"] = "2024-11-05";
    JsonObject caps = r["capabilities"].to<JsonObject>();
    caps["tools"].to<JsonObject>();
    JsonObject info = r["serverInfo"].to<JsonObject>();
    info["name"] = "s3-bench-node";
    info["version"] = "1.0.0";
    String s;
    serializeJson(out, s);
    return s;
  }
  if (strcmp(method, "tools/list") == 0) {
    String s;
    s.reserve(720);
    s = "{\"jsonrpc\":\"2.0\",\"id\":";
    if (id.is_int) s += id.number; else { s += '"'; s += id.text; s += '"'; }
    s += ",\"result\":{\"tools\":";
    s += TOOLS_ARRAY;
    s += "}}";
    return s;
  }
  if (strcmp(method, "tools/call") != 0) return rpc_error(id, -32601, "method not found");
  char key[44];
  if (id.is_int) snprintf(key, sizeof(key), "i:%lld", id.number);
  else snprintf(key, sizeof(key), "s:%s", id.text);
  for (size_t i = 0; i < 8; ++i) {
    if (dedup[i].used && strcmp(dedup[i].key, key) == 0) return String(dedup[i].reply);
  }
  const char* name = doc["params"]["name"] | "";
  JsonObjectConst args = doc["params"]["arguments"].as<JsonObjectConst>();
  String reply;
  if (args.isNull()) {
    reply = tool_result(id, true, "rejected: arguments must be an object");
  } else if (strcmp(name, "self.bench_indicator.set_relay") == 0) {
    bool enabled = false;
    if (!valid_relay_args(args, enabled)) {
      reply = tool_result(id, true, "rejected: invalid relay arguments");
    } else {
      relay_apply(enabled);
      reply = tool_result(id, false, enabled ? "applied: relay on; output unverified"
                                             : "applied: relay off; output unverified");
    }
  } else if (strcmp(name, "self.bench_indicator.set_pixels") == 0) {
    uint8_t r = 0, g = 0, b = 0, br = 0;
    if (!valid_pixel_args(args, r, g, b, br)) {
      reply = tool_result(id, true, "rejected: invalid pixel arguments");
    } else if (!pixels_apply(r, g, b, br)) {
      reply = tool_result(id, true, "failed: pixel transmit error");
    } else {
      reply = tool_result(id, false, "applied: pixels set; output unverified");
    }
  } else {
    reply = tool_result(id, true, "rejected: unknown tool");
  }
  DedupEntry& e = dedup[dedup_next];
  snprintf(e.key, sizeof(e.key), "%s", key);
  snprintf(e.reply, sizeof(e.reply), "%s", reply.c_str());
  e.used = true;
  dedup_next = (dedup_next + 1) % 8;
  return reply;
}

char line[MAX_RPC_FRAME + 1];
size_t line_len = 0;
bool discard_frame = false;

void handle_serial() {
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c == '\n' || c == '\r') {
      if (discard_frame) { discard_frame = false; line_len = 0; continue; }
      if (line_len > 0) {
        line[line_len] = 0;
        const String reply = handle_rpc(line);
        if (reply.length() > 0) Serial.println(reply);
        line_len = 0;
      }
    } else if (c == 0 || line_len >= MAX_RPC_FRAME) {
      discard_frame = true;
    } else {
      line[line_len++] = c;
    }
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  relay_init();
  delay(300);
  Serial.println("mcp bench node starting");
  if (!pixels_init()) { Serial.println("pixel RMT init failed"); while (true) delay(1000); }
  clear_session();
}

void loop() {
  handle_serial();
  delay(5);
}
