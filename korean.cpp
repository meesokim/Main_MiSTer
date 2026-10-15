#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include <string>
#include "korean.h"
#include "korean_data.h"

extern unsigned char charfont[256][8];

// Mapping structure for dynamic Hangul glyph slots
// We use slots 151 to 255 (105 slots total) to avoid conflicting with box/arrow symbols
#define KOREAN_START_SLOT 151
#define KOREAN_MAX_SLOTS  105


static const int jung_to_lookup_idx[21] = {
	3,  4,  5,  6,  7,  10, 11, 12, 13, 14,
	15, 18, 19, 20, 21, 22, 23, 26, 27, 28, 29
};

static const int jong_to_lookup_idx[28] = {
	0,  // none
	2,  3,  4,  5,  6,  7,  8,  9,  10,
	11, 12, 13, 14, 15, 16, 17, 19, 20,
	21, 22, 23, 24, 25, 26, 27, 28, 29
};

// Generates 8x8 Hangul bitmap dynamically on-the-fly from Jamo tables
void generate_hangul_bitmap(uint16_t unicode_char, unsigned char out_bitmap[8])
{
	memset(out_bitmap, 0, 8);
	if (unicode_char < 0xAC00 || unicode_char > 0xD7A3) return;

	uint16_t base = unicode_char - 0xAC00;
	int jong = base % 28;
	int jung = (base / 28) % 21;
	int cho  = (base / 28) / 21;

	int lookup_cho = cho + 2;
	int lookup_jung = jung_to_lookup_idx[jung];
	int lookup_jong = (jong > 0) ? jong_to_lookup_idx[jong] : 0;

	int idx = 0;
	if (jong > 0)
	{
		// Draw Coda (Jongseong)
		int coda_pos = lookup_jong * 8;
		for (int i = 0; i < 8; i++) out_bitmap[i] |= codaData[coda_pos + i];

		// Draw Nucleus (Jungseong) index 1
		int nucleus_pos = lookup_jung * 8;
		for (int i = 0; i < 8; i++) out_bitmap[i] |= nucleusData[1][nucleus_pos + i];

		// Select Choseong variant index based on Jungseong
		switch (jung)
		{
			case 0:  // ㅏ
			case 1:  // ㅐ
			case 2:  // ㅑ
			case 3:  // ㅒ
			case 4:  // ㅓ
			case 5:  // ㅔ
			case 6:  // ㅕ
			case 7:  // ㅖ
			case 20: // ㅣ
				idx = 3;
				break;
			case 8:  // ㅗ
			case 12: // ㅛ
			case 13: // ㅜ
			case 17: // ㅠ
			case 18: // ㅡ
				idx = 4;
				break;
			case 9:  // ㅘ
			case 10: // ㅙ
			case 11: // ㅚ
			case 14: // ㅝ
			case 15: // ㅞ
			case 16: // ㅟ
			case 19: // ㅢ
				idx = 5;
				break;
			default:
				break;
		}
	}
	else
	{
		// Draw Nucleus (Jungseong) index 0
		int nucleus_pos = lookup_jung * 8;
		for (int i = 0; i < 8; i++) out_bitmap[i] |= nucleusData[0][nucleus_pos + i];

		// Select Choseong variant index based on Jungseong
		switch (jung)
		{
			case 0:  // ㅏ
			case 1:  // ㅐ
			case 2:  // ㅑ
			case 3:  // ㅒ
			case 4:  // ㅓ
			case 5:  // ㅔ
			case 6:  // ㅕ
			case 7:  // ㅖ
			case 20: // ㅣ
				idx = 0;
				break;
			case 8:  // ㅗ
			case 12: // ㅛ
			case 13: // ㅜ
			case 17: // ㅠ
			case 18: // ㅡ
				idx = 1;
				break;
			case 9:  // ㅘ
			case 10: // ㅙ
			case 11: // ㅚ
			case 14: // ㅝ
			case 15: // ㅞ
			case 16: // ㅟ
			case 19: // ㅢ
				idx = 2;
				break;
			default:
				break;
		}
	}

	// Draw Onset (Choseong)
	int onset_pos = lookup_cho * 8;
	for (int i = 0; i < 8; i++) out_bitmap[i] |= onsetData[idx][onset_pos + i];
}

static uint8_t unicode_to_slot_lut[11172]; // 0xAC00 to 0xD7A3: 0 = unmapped, >0 = slot index
static uint16_t slot_to_unicode[KOREAN_MAX_SLOTS];
static int static_slot_count = 0;
static int next_dynamic_slot = 0;

void reset_korean_map()
{
	// Preserve pre-rendered static dictionary slots (0 .. static_slot_count - 1)
	// Only reset dynamically allocated slots
	for (int i = static_slot_count; i < KOREAN_MAX_SLOTS; i++)
	{
		uint16_t old_u = slot_to_unicode[i];
		if (old_u >= 0xAC00 && old_u <= 0xD7A3)
		{
			unicode_to_slot_lut[old_u - 0xAC00] = 0;
		}
		slot_to_unicode[i] = 0;
	}
	next_dynamic_slot = 0;
}

uint16_t get_mapped_unicode(unsigned char c)
{
	if (c >= KOREAN_START_SLOT && c < KOREAN_START_SLOT + KOREAN_MAX_SLOTS)
	{
		return slot_to_unicode[c - KOREAN_START_SLOT];
	}
	return 0;
}

// O(1) Hangul slot lookup & dynamic allocation
static inline unsigned char get_hangul_slot(uint16_t u_char)
{
	if (u_char >= 0xAC00 && u_char <= 0xD7A3)
	{
		uint8_t slot = unicode_to_slot_lut[u_char - 0xAC00];
		if (slot) return slot; // 1-clock O(1) instant return!

		// Dynamic slot round-robin allocation
		int dyn_slots = KOREAN_MAX_SLOTS - static_slot_count;
		if (dyn_slots <= 0) dyn_slots = 1;
		int slot_idx = static_slot_count + (next_dynamic_slot % dyn_slots);
		next_dynamic_slot = (next_dynamic_slot + 1) % dyn_slots;

		uint16_t old_u = slot_to_unicode[slot_idx];
		if (old_u >= 0xAC00 && old_u <= 0xD7A3)
		{
			unicode_to_slot_lut[old_u - 0xAC00] = 0;
		}

		uint8_t new_slot = (uint8_t)(KOREAN_START_SLOT + slot_idx);
		slot_to_unicode[slot_idx] = u_char;
		unicode_to_slot_lut[u_char - 0xAC00] = new_slot;

		// Generate bitmap on-the-fly and write directly to charfont
		unsigned char bmp[8];
		generate_hangul_bitmap(u_char, bmp);
		memcpy(charfont[new_slot], bmp, 8);

		return new_slot;
	}
	return '?';
}

// Decodes a UTF-8 character with bounds-checking to prevent overruns on truncated bytes
static inline uint32_t decode_utf8(const char* &s)
{
	uint32_t c = (unsigned char)*s++;
	if (c < 0x80 || !c) return c;
	if ((c & 0xE0) == 0xC0)
	{
		if (!*s) return c;
		uint32_t c2 = (unsigned char)*s++;
		return ((c & 0x1F) << 6) | (c2 & 0x3F);
	}
	if ((c & 0xF0) == 0xE0)
	{
		if (!*s) return c;
		uint32_t c2 = (unsigned char)*s++;
		if (!*s) return c;
		uint32_t c3 = (unsigned char)*s++;
		return ((c & 0x0F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
	}
	if ((c & 0xF8) == 0xF0)
	{
		if (!*s) return c;
		uint32_t c2 = (unsigned char)*s++;
		if (!*s) return c;
		uint32_t c3 = (unsigned char)*s++;
		if (!*s) return c;
		uint32_t c4 = (unsigned char)*s++;
		return ((c & 0x07) << 18) | ((c2 & 0x3F) << 12) | ((c3 & 0x3F) << 6) | (c4 & 0x3F);
	}
	return c;
}

struct TranslationEntry {
	const char* english;
	const char* korean;
};

static const TranslationEntry translation_dict[] = {
	{ "System Settings", "시스템 설정" },
	{ "Reset settings?", "설정을 초기화할까요?" },
	{ "Reset Minimig?", "Minimig를 초기화할까요?" },
	{ "Reset settings", "설정 초기화" },
	{ "Save settings", "설정 저장" },
	{ "Lock OSD", "OSD 잠금" },
	{ "Button/Key remap", "버튼/키 매핑" },
	{ "Reset player assignment", "플레이어 할당 재설정" },
	{ "Video processing", "비디오 설정" },
	{ "DIP Switches", "DIP 스위치" },
	{ "Core", "코어" },
	{ "Help", "도움말" },
	{ "About", "정보" },
	{ "Reboot (hold \x16 cold reboot)", "재부팅 (길게 누르면 콜드)" },
	{ "Reboot", "재부팅" },
	{ "Load preset", "프리셋 불러오기" },
	{ "Saving...", "저장 중..." },
	{ "Loading...", "불러오는 중..." },
	{ "Select", "선택" },
	{ "back", "뒤로" },
	{ "Back", "뒤로" },
	{ "exit", "종료" },
	{ "Exit", "종료" },
	{ "Yes", "예" },
	{ "No", "아니오" },
	{ "OK", "확인" },
	{ "Cancel", "취소" },
	{ "Error", "오류" },
	{ "Success", "성공" },
	{ "Warning", "경고" },
	{ "Information", "정보" },
	{ "No files!", "파일 없음!" },
	{ "Scanlines:  ", "스캔라인:  " },
	{ "Scale:  ", "배율:  " },
	{ "Filter:  ", "필터:  " },
	{ "Audio filter:  ", "오디오 필터:  " },
	{ "Aspect ratio:  ", "화면비:  " },
	{ "Custom aspect:  ", "사용자 지정 화면비:  " },
	{ "Custom aspect", "사용자 화면비" },
	{ "Palette:  ", "팔레트:  " },
	{ "Scanlines", "스캔라인" },
	{ "Audio filter", "오디오 필터" },
	{ "Reset", "재설정" },
	{ "Save", "저장" },
	{ "Load", "로드" },
	{ "Delete", "삭제" },
	{ "Rename", "이름 변경" },
	{ "Create Folder", "폴더 생성" },
	{ "Create folder", "폴더 생성" },
	{ "File Manager", "파일 관리자" },
	{ "Options", "옵션" },
	{ "Video", "비디오" },
	{ "Audio", "오디오" },
	{ "Cold reboot", "콜드 재부팅" }
};

struct DictEntry {
	const char* english;
	size_t en_len;
	char premapped_ko[128];
	size_t premapped_len;
};

static const int dict_size = sizeof(translation_dict) / sizeof(translation_dict[0]);
static DictEntry sorted_dict[dict_size];
static bool dict_initialized = false;

static void initialize_dictionary()
{
	if (dict_initialized) return;

	// 1. Pre-render and assign permanent slots for all Korean characters in translation dictionary
	for (int i = 0; i < dict_size; i++)
	{
		const char* s = translation_dict[i].korean;
		while (*s)
		{
			uint32_t u_char = decode_utf8(s);
			if (u_char >= 0xAC00 && u_char <= 0xD7A3)
			{
				if (!unicode_to_slot_lut[u_char - 0xAC00] && static_slot_count < KOREAN_MAX_SLOTS - 5)
				{
					int slot_idx = static_slot_count++;
					uint8_t slot = (uint8_t)(KOREAN_START_SLOT + slot_idx);
					slot_to_unicode[slot_idx] = (uint16_t)u_char;
					unicode_to_slot_lut[u_char - 0xAC00] = slot;

					unsigned char bmp[8];
					generate_hangul_bitmap((uint16_t)u_char, bmp);
					memcpy(charfont[slot], bmp, 8);
				}
			}
		}
	}

	// 2. Pre-compile Korean translations into single-byte mapped Hangul slot sequences
	for (int i = 0; i < dict_size; i++)
	{
		sorted_dict[i].english = translation_dict[i].english;
		sorted_dict[i].en_len = strlen(translation_dict[i].english);

		char* dest = sorted_dict[i].premapped_ko;
		char* dest_end = dest + sizeof(sorted_dict[i].premapped_ko) - 1;
		const char* src = translation_dict[i].korean;

		while (*src && dest < dest_end)
		{
			const char* prev_src = src;
			uint32_t u = decode_utf8(src);
			if (u >= 0xAC00 && u <= 0xD7A3)
			{
				*dest++ = (char)get_hangul_slot((uint16_t)u);
			}
			else
			{
				int bytes = src - prev_src;
				for (int b = 0; b < bytes && dest < dest_end; b++)
				{
					*dest++ = prev_src[b];
				}
			}
		}
		*dest = '\0';
		sorted_dict[i].premapped_len = dest - sorted_dict[i].premapped_ko;
	}

	// 3. Sort dictionary by english length descending (longest prefix match first)
	for (int i = 0; i < dict_size - 1; i++)
	{
		for (int j = i + 1; j < dict_size; j++)
		{
			if (sorted_dict[j].en_len > sorted_dict[i].en_len)
			{
				DictEntry temp = sorted_dict[i];
				sorted_dict[i] = sorted_dict[j];
				sorted_dict[j] = temp;
			}
		}
	}

	dict_initialized = true;
}

static inline bool find_dict_match(const char* stripped, const DictEntry** out_entry, const char** out_remaining)
{
	char first = stripped[0];
	if (!first) return false;

	for (int i = 0; i < dict_size; i++)
	{
		const DictEntry& e = sorted_dict[i];
		if (e.english[0] == first && strncmp(stripped, e.english, e.en_len) == 0)
		{
			*out_entry = &e;
			*out_remaining = stripped + e.en_len;
			return true;
		}
	}
	return false;
}

// Maps UTF-8 Korean string into dest buffer using dynamic Hangul slots
static char* map_hangul_to_buffer(const char* src, char* dest, char* dest_end)
{
	while (*src && dest < dest_end)
	{
		const char* prev_src = src;
		uint32_t u_char = decode_utf8(src);

		if (u_char >= 0xAC00 && u_char <= 0xD7A3)
		{
			unsigned char slot = get_hangul_slot((uint16_t)u_char);
			*dest++ = (char)slot;
		}
		else
		{
			int bytes_to_copy = src - prev_src;
			for (int b = 0; b < bytes_to_copy && dest < dest_end; b++)
			{
				*dest++ = prev_src[b];
			}
		}
	}
	return dest;
}

const char* translate_and_map(const char* s)
{
	if (!s || !*s) return "";

	initialize_dictionary();

	// 1. Measure leading spaces
	int lead_spaces = 0;
	while (s[lead_spaces] == ' ') lead_spaces++;
	const char* stripped = s + lead_spaces;

	const DictEntry* matched = NULL;
	const char* remaining = NULL;
	bool has_match = find_dict_match(stripped, &matched, &remaining);

	if (!has_match)
	{
		// Check for multibyte UTF-8 characters (>= 0x80)
		const unsigned char* p = (const unsigned char*)stripped;
		bool has_korean = false;
		while (*p)
		{
			if (*p >= 0x80)
			{
				has_korean = true;
				break;
			}
			p++;
		}

		// Fast path: pure ASCII and no dictionary match -> instant return of original pointer
		if (!has_korean)
		{
			return s;
		}
	}

	// 2. Circular static buffers
	static char out_bufs[4][512];
	static int out_buf_idx = 0;

	char* out = out_bufs[out_buf_idx];
	out_buf_idx = (out_buf_idx + 1) % 4;

	char* dest = out;
	char* dest_end = out + 511;

	// Fill leading spaces
	for (int i = 0; i < lead_spaces && dest < dest_end; i++)
	{
		*dest++ = ' ';
	}

	if (has_match)
	{
		// Copy pre-encoded Hangul slot bytes directly (0 decode, 0 lookup, 0 bitmap generation)
		size_t ko_len = matched->premapped_len;
		if (dest + ko_len >= dest_end) ko_len = dest_end - dest;
		memcpy(dest, matched->premapped_ko, ko_len);
		dest += ko_len;

		// Process remaining suffix if present
		if (remaining && *remaining)
		{
			dest = map_hangul_to_buffer(remaining, dest, dest_end);
		}
	}
	else
	{
		dest = map_hangul_to_buffer(stripped, dest, dest_end);
	}

	*dest = '\0';
	return out;
}



