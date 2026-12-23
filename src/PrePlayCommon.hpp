#pragma once
#include <cstdint>

// PrePlay <-> PrePlay Expander link message (right-side expander).
static constexpr uint32_t PP_MSG_MAGIC = 0x50504C59; // "PPLY"
static constexpr uint32_t PP_MSG_VERSION = 1;
static constexpr int PP_STEMS = 16;

struct PrePlayMsg {
	uint32_t magic = PP_MSG_MAGIC;
	uint32_t version = PP_MSG_VERSION;
	bool valid = false;
	float left[PP_STEMS] = {};
	float right[PP_STEMS] = {};
};
