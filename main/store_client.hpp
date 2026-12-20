// ARMOR-NODE-SOLAR - the question to the server's store of firmware packages: "is there a version newer than mine for this type and board?". It runs only when somebody asks (the button of the panel),
// never on a timer, and it only tells: nothing is downloaded or installed from the answer (the installation stays on the update path that exists, with its signature and hash checked on the node).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// HTTPS to the address the settings name (`firmware_store.url`), trusting the authority the node already keeps for its broker (`mqtt.ca_pem`) and no other, with the token of the node as a bearer
// (`firmware_store.token`, or the one of the direct API where the node has it). The token is never written to the log and never given to the panel. The rules (address, answer, decision, notice)
// are core/store_check.hpp's and are tested on a computer; this file is the connection.
#pragma once
#include <string>

#include "core/store_check.hpp"

namespace armor::store_client {

enum class Started { kStarted, kBusy, kNotReady };

// Looks at the settings and, when the node may ask, starts the question in a task of its own (the web server has one thread and a TLS request takes seconds) and returns at once.
//   kNotReady: the switch is off or something is missing; the notice says which, and nothing was sent.
//   kBusy:     a question is already running.
// `board_id` is the board of this build (board::kId); `fallback_token` is the node's token of the direct API, "" where it has none; `ca_pem` is `mqtt.ca_pem`.
Started ask(const store_check::Setup& setup, const std::string& ca_pem, const std::string& fallback_token, const char* board_id, const std::string& node_id);

// The notice for the panel and the status: {"asking":bool,"state":"idle|off|store_off|up_to_date|newer|failed", ...}. In RAM only; a restart forgets it.
std::string notice_json();

}  // namespace armor::store_client
