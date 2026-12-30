// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
#include "UI/NexusPatch.h"

#include <cstdint>
#include <cstring>

#include "zlib.h"

namespace Nexus {

static constexpr size_t MAX_SIZE = 256 * 1024 * 1024;  // Más grande que cualquier cartucho.
static const char *const g_broken = "El parche está dañado.";
static const char *const g_wrong = "El parche es para otra versión de este juego.";

static uint32_t Crc(const std::string &data, size_t size) { return (uint32_t)crc32(0, (const Bytef *)data.data(), (uInt)size); }

static std::string ApplyIPS(const std::string &patch, std::string *rom) {
	std::string out = *rom;
	size_t at = 5;
	const auto byte = [&](size_t i) { return (size_t)(uint8_t)patch[i]; };
	while (true) {
		if (at + 3 > patch.size()) {
			return g_broken;
		}
		if (!patch.compare(at, 3, "EOF") ) {
			at += 3;
			if (at + 3 == patch.size()) {
				const size_t cut = byte(at) << 16 | byte(at + 1) << 8 | byte(at + 2);
				if (cut < out.size()) {
					out.resize(cut);
				}
			}
			break;
		}
		if (at + 5 > patch.size()) {
			return g_broken;
		}
		const size_t offset = byte(at) << 16 | byte(at + 1) << 8 | byte(at + 2);
		size_t size = byte(at + 3) << 8 | byte(at + 4);
		at += 5;
		const bool repeat = size == 0;
		if (repeat) {
			if (at + 3 > patch.size()) {
				return g_broken;
			}
			size = byte(at) << 8 | byte(at + 1);
			at += 2;
		} else if (at + size > patch.size()) {
			return g_broken;
		}
		if (offset + size > out.size()) {
			out.resize(offset + size);
		}
		if (repeat) {
			memset(&out[offset], patch[at], size);
			at++;
		} else {
			memcpy(&out[offset], &patch[at], size);
			at += size;
		}
	}
	rom->swap(out);
	return "";
}

// Los números de .ups y .bps ocupan lo que haga falta. false si se acaba el archivo.
static bool Number(const std::string &patch, size_t *at, size_t end, uint64_t *value) {
	*value = 0;
	uint64_t shift = 1;
	for (int i = 0; i < 9; i++) {
		if (*at >= end) {
			return false;
		}
		const uint8_t x = (uint8_t)patch[(*at)++];
		*value += (uint64_t)(x & 0x7F) * shift;
		if (x & 0x80) {
			return true;
		}
		shift <<= 7;
		*value += shift;
	}
	return false;
}

static uint32_t Word(const std::string &patch, size_t at) {
	uint32_t value;
	memcpy(&value, patch.data() + at, 4);
	return value;
}

static std::string ApplyUPS(const std::string &patch, std::string *rom) {
	const size_t end = patch.size() - 12;
	size_t at = 4;
	uint64_t sourceSize, targetSize;
	if (!Number(patch, &at, end, &sourceSize) || !Number(patch, &at, end, &targetSize) || targetSize > MAX_SIZE) {
		return g_broken;
	}
	if (sourceSize != rom->size() || Word(patch, end) != Crc(*rom, rom->size())) {
		return g_wrong;
	}
	std::string out = *rom;
	out.resize((size_t)targetSize);
	uint64_t pos = 0;
	while (at < end) {
		uint64_t skip;
		if (!Number(patch, &at, end, &skip) || skip > MAX_SIZE) {
			return g_broken;
		}
		pos += skip;
		while (true) {
			if (at >= end) {
				return g_broken;
			}
			const char x = patch[at++];
			if (pos < out.size()) {
				out[(size_t)pos] ^= x;
			}
			pos++;
			if (!x) {
				break;
			}
		}
	}
	if (Crc(out, out.size()) != Word(patch, end + 4)) {
		return g_broken;
	}
	rom->swap(out);
	return "";
}

static std::string ApplyBPS(const std::string &patch, std::string *rom) {
	const size_t end = patch.size() - 12;
	size_t at = 4;
	uint64_t sourceSize, targetSize, metadata;
	if (!Number(patch, &at, end, &sourceSize) || !Number(patch, &at, end, &targetSize) || !Number(patch, &at, end, &metadata) || targetSize > MAX_SIZE || metadata > end - at) {
		return g_broken;
	}
	at += (size_t)metadata;
	if (sourceSize != rom->size() || Word(patch, end) != Crc(*rom, rom->size())) {
		return g_wrong;
	}
	std::string out;
	out.reserve((size_t)targetSize);
	int64_t source = 0, target = 0;
	while (at < end) {
		uint64_t action;
		if (!Number(patch, &at, end, &action)) {
			return g_broken;
		}
		const uint64_t length = (action >> 2) + 1;
		if (out.size() + length > targetSize) {
			return g_broken;
		}
		const int kind = action & 3;
		if (kind == 0) {
			if (out.size() + length > rom->size()) {
				return g_broken;
			}
			out.append(*rom, out.size(), (size_t)length);
		} else if (kind == 1) {
			if (length > end - at) {
				return g_broken;
			}
			out.append(patch, at, (size_t)length);
			at += (size_t)length;
		} else {
			uint64_t move;
			if (!Number(patch, &at, end, &move) || move > MAX_SIZE * 2) {
				return g_broken;
			}
			int64_t &from = kind == 2 ? source : target;
			from += (move & 1) ? -(int64_t)(move >> 1) : (int64_t)(move >> 1);
			if (from < 0 || (kind == 2 ? from + (int64_t)length > (int64_t)rom->size() : from >= (int64_t)out.size())) {
				return g_broken;
			}
			for (uint64_t i = 0; i < length; i++) {
				out += kind == 2 ? (*rom)[(size_t)from] : out[(size_t)from];  // De uno en uno: puede copiar lo que acaba de escribir.
				from++;
			}
		}
	}
	if (out.size() != targetSize || Crc(out, out.size()) != Word(patch, end + 4)) {
		return g_broken;
	}
	rom->swap(out);
	return "";
}

std::string ApplyPatch(const std::string &patch, std::string *rom) {
	if (patch.size() >= 8 && !patch.compare(0, 5, "PATCH")) {
		return ApplyIPS(patch, rom);
	}
	if (patch.size() >= 19 && (!patch.compare(0, 4, "UPS1") || !patch.compare(0, 4, "BPS1"))) {
		if (Crc(patch, patch.size() - 4) != Word(patch, patch.size() - 4)) {
			return g_broken;
		}
		return patch[0] == 'U' ? ApplyUPS(patch, rom) : ApplyBPS(patch, rom);
	}
	return "Ese archivo no es un parche .ips, .ups ni .bps.";
}

}  // namespace Nexus
