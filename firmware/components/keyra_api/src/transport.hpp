#pragma once

// A separate image family for newly provisioned boards. No protocol negotiation:
// the provisioned image never serves plaintext and never accepts a legacy update.
namespace keyra::api::transport {
#ifdef KEYRA_PROVISIONED
inline constexpr bool kTls = true;
inline constexpr char kBase[] = "https://keyra.local/";
inline constexpr char kScheme[] = "https://";
inline constexpr char kCookie[] = "; HttpOnly; Secure; SameSite=Strict; Path=/";
#else
inline constexpr bool kTls = false;
inline constexpr char kBase[] = "http://keyra.local/";
inline constexpr char kScheme[] = "http://";
inline constexpr char kCookie[] = "; HttpOnly; SameSite=Strict; Path=/";
#endif
}  // namespace keyra::api::transport
