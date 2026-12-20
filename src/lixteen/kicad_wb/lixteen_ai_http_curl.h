#pragma once

#include "lixteen/ai/ai_check_engine.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

/// libcurl-backed HTTP POST transport for M3 AI API calls (bypasses system proxy for loopback).
lixteen::ai::AiHttpResponse LixteenLibCurlHttpTransport(
    const lixteen::ai::AiHttpRequest& req,
    const std::atomic<bool>* cancel_flag);

