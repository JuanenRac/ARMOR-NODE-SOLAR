// A.R.M.O.R. host test - the edges of the signature check of the commands (core/command_sig.hpp): every refusal, the memory of nonces, the clock window and the replay floor. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>

#include "../core/command_sig.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

namespace cs = armor::command_sig;

const std::string kKey(64, 'a');
const std::string kNonce = "0123456789abcdef";

// The body of a command with a timestamp and a nonce, and the same signed with `key`.
std::string body_of(long long stamp, const std::string& nonce = kNonce) {
  std::string body = "{\"cmd\":\"x\"";
  if (stamp >= 0) body += ",\"timestamp_ms\":" + std::to_string(stamp);
  return body + ",\"nonce\":\"" + nonce + "\"}";
}
std::string signed_of(const std::string& body, const std::string& key = kKey) {
  return body.substr(0, body.size() - 1) + ",\"sig\":\"" + cs::signature_of(key, body) + "\"}";
}
}  // namespace

int main() {
  // the words of the verdicts
  CHECK(std::string(cs::to_text(cs::Verdict::kOk)) == "ok" && std::string(cs::to_text(cs::Verdict::kNoKey)) == "no_key");
  CHECK(std::string(cs::to_text(cs::Verdict::kNoSignature)) == "no_signature" && std::string(cs::to_text(cs::Verdict::kBadSignature)) == "bad_signature");
  CHECK(std::string(cs::to_text(cs::Verdict::kNoNonce)) == "no_nonce" && std::string(cs::to_text(cs::Verdict::kReplay)) == "replay");
  CHECK(std::string(cs::to_text(cs::Verdict::kStale)) == "stale");
  CHECK(std::string(cs::to_text(static_cast<cs::Verdict>(99))) == "?");

  // the memory of nonces is a ring: the oldest is forgotten after kNonceMemory newer ones
  cs::NonceCache cache;
  CHECK(!cache.seen("a"));
  cache.remember("a");
  CHECK(cache.seen("a") && !cache.seen("b"));
  for (std::size_t i = 0; i < cs::kNonceMemory - 1; ++i) cache.remember("n" + std::to_string(i));
  CHECK(cache.seen("a"));                      // still inside the memory
  cache.remember("last");
  CHECK(!cache.seen("a") && cache.seen("last"));   // pushed out by the one that came round
  cache.clear();
  CHECK(!cache.seen("last") && !cache.seen("n1"));

  // a key is 64 lowercase hex digits
  CHECK(cs::key_is_valid(kKey) && cs::key_is_valid(std::string(64, '0')));
  CHECK(!cs::key_is_valid(std::string(63, 'a')) && !cs::key_is_valid(std::string(65, 'a')) && !cs::key_is_valid(""));
  CHECK(!cs::key_is_valid(std::string(63, 'a') + "A") && !cs::key_is_valid(std::string(63, 'a') + "g"));
  CHECK(cs::signature_of("zz", "body").empty());                     // not hex: no signature
  CHECK(cs::signature_of(kKey, "body").size() == cs::kSigHex);

  // split: the ending must be exactly the signature
  std::string body;
  std::string_view sig;
  const std::string good = signed_of(body_of(1000));
  CHECK(cs::split(good, body, sig) && body == body_of(1000) && sig.size() == cs::kSigHex);
  CHECK(!cs::split("", body, sig) && !cs::split("{}", body, sig));
  CHECK(!cs::split(std::string(cs::kEndingStart.size() + cs::kSigHex + 2, 'x'), body, sig));           // as long as an ending but nothing else
  std::string no_marker = good;
  no_marker.replace(no_marker.find("\"sig\""), 5, "\"sag\"");
  CHECK(!cs::split(no_marker, body, sig));
  std::string capital = good;
  capital[capital.size() - 5] = 'F';
  CHECK(!cs::split(capital, body, sig));                              // the signature is lowercase hex
  std::string no_close = good;
  no_close[no_close.size() - 2] = '\'';
  CHECK(!cs::split(no_close, body, sig));

  // nonce_of
  std::string nonce;
  CHECK(cs::nonce_of(body_of(5), nonce) && nonce == kNonce);
  CHECK(!cs::nonce_of("{}", nonce) && !cs::nonce_of("", nonce));
  CHECK(cs::nonce_of("{\"a\":1,\"nonce\":\"0123456789abcdef\"}", nonce));
  CHECK(!cs::nonce_of("{\"a\":1,\"nonxe\":\"0123456789abcdef\"}", nonce));
  CHECK(!cs::nonce_of("{\"a\":1,\"nonce\":\"0123456789abcdef\"x", nonce));            // no closing quote and brace
  CHECK(!cs::nonce_of(body_of(5, "0123456789abcdeg"), nonce));                         // not hex
  CHECK(!cs::nonce_of(body_of(5, "0123456789ABCDEF"), nonce));
  CHECK(!cs::nonce_of(body_of(5, "0123456789abcde"), nonce));                          // fifteen digits

  // timestamp_of
  CHECK(cs::timestamp_of(body_of(1234)) == 1234);
  CHECK(cs::timestamp_of(body_of(-1)) == -1);                                          // none in the body
  CHECK(cs::timestamp_of("{\"timestamp_ms\":\"12\"}") == -1);                          // not digits right after the name
  CHECK(cs::timestamp_of("{\"timestamp_ms\":}") == -1);
  CHECK(cs::timestamp_of("{\"timestamp_ms\":0}") == 0);
  CHECK(cs::timestamp_of("{\"timestamp_ms\":1234567890123456789}") == 123456789012345);   // read up to fifteen digits
  CHECK(cs::timestamp_of("{\"timestamp_ms\":42") == 42);                               // the end of the text stops the number

  // verify, one refusal at a time
  cs::NonceCache c;
  const std::int64_t now = 1'700'000'000'000LL;
  const std::string fresh = signed_of(body_of(now));
  CHECK(cs::verify(fresh, "short", c, now) == cs::Verdict::kNoKey);
  CHECK(cs::verify("not a command", kKey, c, now) == cs::Verdict::kNoSignature);
  const std::string no_nonce_body = "{\"cmd\":\"x\"}";
  CHECK(cs::verify(signed_of(no_nonce_body), kKey, c, now) == cs::Verdict::kNoNonce);
  CHECK(cs::verify(signed_of(body_of(now), std::string(64, 'b')), kKey, c, now) == cs::Verdict::kBadSignature);
  CHECK(cs::verify(fresh, std::string(64, 'b'), c, now) == cs::Verdict::kBadSignature);
  std::string tampered = fresh;
  tampered[2] = 'X';
  CHECK(cs::verify(tampered, kKey, c, now) == cs::Verdict::kBadSignature);
  CHECK(!c.seen(kNonce));                                                              // a forged command is not remembered
  CHECK(cs::verify(fresh, kKey, c, now) == cs::Verdict::kOk);
  CHECK(cs::verify(fresh, kKey, c, now) == cs::Verdict::kReplay);                      // the same command again
  CHECK(cs::verify(signed_of(body_of(now, "1111111111111111")), kKey, c, now) == cs::Verdict::kOk);   // a new nonce passes

  // the clock window
  cs::NonceCache w;
  CHECK(cs::verify(signed_of(body_of(now + cs::kFreshMs, "aaaaaaaaaaaaaaa1")), kKey, w, now) == cs::Verdict::kOk);       // edge, in the future
  CHECK(cs::verify(signed_of(body_of(now + cs::kFreshMs + 1, "aaaaaaaaaaaaaaa2")), kKey, w, now) == cs::Verdict::kStale);
  CHECK(cs::verify(signed_of(body_of(now - cs::kFreshMs, "aaaaaaaaaaaaaaa3")), kKey, w, now) == cs::Verdict::kOk);       // edge, in the past
  CHECK(cs::verify(signed_of(body_of(now - cs::kFreshMs - 1, "aaaaaaaaaaaaaaa4")), kKey, w, now) == cs::Verdict::kStale);
  CHECK(cs::verify(signed_of(body_of(-1, "aaaaaaaaaaaaaaa5")), kKey, w, now) == cs::Verdict::kStale);                      // a valid clock and no timestamp
  CHECK(cs::verify(signed_of(body_of(-1, "aaaaaaaaaaaaaaa6")), kKey, w, 0) == cs::Verdict::kOk);                           // no valid clock: nothing to compare
  CHECK(cs::verify(signed_of(body_of(5, "aaaaaaaaaaaaaaa7")), kKey, w, 0) == cs::Verdict::kOk);
  CHECK(!w.seen("aaaaaaaaaaaaaaa2"));                                                  // a stale command is not remembered either

  // the replay floor kept across a restart
  cs::NonceCache f;
  CHECK(cs::verify(signed_of(body_of(5000, "bbbbbbbbbbbbbbb1")), kKey, f, 0, 5000) == cs::Verdict::kStale);              // not newer than the floor
  CHECK(cs::verify(signed_of(body_of(4999, "bbbbbbbbbbbbbbb2")), kKey, f, 0, 5000) == cs::Verdict::kStale);
  CHECK(cs::verify(signed_of(body_of(5001, "bbbbbbbbbbbbbbb3")), kKey, f, 0, 5000) == cs::Verdict::kOk);
  CHECK(cs::verify(signed_of(body_of(-1, "bbbbbbbbbbbbbbb4")), kKey, f, 0, 5000) == cs::Verdict::kStale);                // no timestamp: not newer
  CHECK(cs::verify(signed_of(body_of(1, "bbbbbbbbbbbbbbb5")), kKey, f, 0, 0) == cs::Verdict::kOk);                       // no floor

  // an order of the control channel comes back without its nonce and signature
  cs::NonceCache o;
  std::string plain;
  CHECK(cs::verify_control(signed_of(body_of(now)), kKey, o, now, plain) == cs::Verdict::kOk);
  CHECK(plain.find("nonce") == std::string::npos && plain.find("sig") == std::string::npos && plain.back() == '}' && plain.find("\"cmd\":\"x\"") != std::string::npos);
  CHECK(cs::verify_control(signed_of(body_of(now)), kKey, o, now, plain) == cs::Verdict::kReplay);
  CHECK(cs::verify_control("plain", kKey, o, now, plain) == cs::Verdict::kNoSignature);

  // who may be read: fail closed when a signature is required, a forged signature never passes
  cs::NonceCache a;
  const std::string unsigned_order = "{\"cmd\":\"x\"}";
  CHECK(cs::control_authorized(false, "", unsigned_order, a, now, plain) && plain == unsigned_order);       // as it always did
  CHECK(!cs::control_authorized(true, kKey, unsigned_order, a, now, plain));
  CHECK(!cs::control_authorized(true, "", unsigned_order, a, now, plain));
  CHECK(!cs::control_authorized(false, kKey, signed_of(body_of(now), std::string(64, 'b')), a, now, plain));  // signed, wrongly, and not required: still refused
  CHECK(cs::control_authorized(true, kKey, signed_of(body_of(now, "cccccccccccccccc")), a, now, plain));
  CHECK(!cs::control_authorized(true, kKey, signed_of(body_of(now, "cccccccccccccccc")), a, now, plain));   // a replay

  std::printf(g_failures == 0 ? "command_sig edges: all checks passed\n" : "command_sig edges: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
