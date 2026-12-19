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
	{ "System", "시스템" },
	{ "Reset settings?", "설정을 초기화할까요?" },
	{ "Reset Minimig?", "Minimig를 리셋할까요?" },
	{ "Reset saved mapping?", "저장된 매핑을 초기화할까요?" },
	{ "Reset player assignment", "플레이어 할당 초기화" },
	{ "Reset System buttons", "시스템 버튼 초기화" },
	{ "Reset UART connection", "UART 연결 초기화" },
	{ "Reset to Defaults", "기본값으로 초기화" },
	{ "Reset to default", "기본값으로 초기화" },
	{ "Reset to apply", "적용하려면 리셋" },
	{ "Reset settings", "설정 초기화" },
	{ "Save settings", "설정 저장" },
	{ "Lock OSD", "OSD 잠금" },
	{ "Define System buttons", "시스템 버튼 설정" },
	{ "Define buttons", "버튼 설정" },
	{ "Button/Key remap", "버튼/키 매핑" },
	{ "Video processing", "비디오 설정" },
	{ "DIP Switches", "DIP 스위치" },
	{ "Misc. Options", "기타 옵션" },
	{ "Select INI", "INI 선택" },
	{ "Use dpad/cursor to select", "방향키로 선택하세요" },
	{ "A/Enter to confirm", "A/Enter로 확인" },
	{ "Core Volume: ", "코어 볼륨: " },
	{ "Global Volume: ", "전체 볼륨: " },
	{ "< Mute >", "< 음소거 >" },
	{ "< none >", "< 없음 >" },
	{ "Config: ", "설정: " },
	{ "Config", "설정" },
	{ "Core", "코어 선택" },
	{ "Help", "도움말" },
	{ "About", "정보" },
	{ "Information", "시스템 정보" },
	{ "Manual", "매뉴얼" },
	{ "Cheats", "치트" },
	{ "Reboot (hold \x16 cold reboot)", "재부팅 (\x16 길게: 콜드 부팅)" },
	{ "Reboot mt32-pi", "mt32-pi 재부팅" },
	{ "Cold reboot", "콜드 부팅" },
	{ "Reboot", "재부팅" },
	{ "Load preset", "프리셋 불러오기" },
	{ "Load Slot 1 ROM", "슬롯 1 ROM 불러오기" },
	{ "Saving...", "저장 중..." },
	{ "Loading...", "불러오는 중..." },
	{ "SPACE to exit", "SPACE: 닫기" },
	{ "Ctrl+ESC to exit", "Ctrl+ESC: 닫기" },
	{ "Select", "선택" },
	{ "Back", "뒤로" },
	{ "Exit", "닫기" },
	{ "Yes", "예" },
	{ "No", "아니오" },
	{ "OK", "확인" },
	{ "Cancel", "취소" },
	{ "Error", "오류" },
	{ "Success", "성공" },
	{ "Warning", "경고" },
	{ "No files!", "파일 없음!" },
	{ "Video filter: NearNeighbour", "비디오 필터: 기본" },
	{ "Horz filter: ", "수평 필터: " },
	{ "Vert filter: ", "수직 필터: " },
	{ "Scan filter: ", "스캔 필터: " },
	{ "Intl filter: ", "인터레이스 필터: " },
	{ "Gamma correction - ", "감마 보정 - " },
	{ "Shadow Mask - ", "섀도우 마스크 - " },
	{ "Audio filter - ", "오디오 필터 - " },
	{ "Audio filter:  ", "오디오 필터:  " },
	{ "Audio filter", "오디오 필터" },
	{ "UART mode (", "UART 모드 (" },
	{ "UART Mode", "UART 모드" },
	{ "UART Baud Rate", "UART 전송 속도" },
	{ "mt32-pi Control", "mt32-pi 제어" },
	{ "Change Soundfont", "사운드폰트 변경" },
	{ "Scanlines:  ", "스캔라인:  " },
	{ "Scanlines", "스캔라인" },
	{ "Scale:  ", "배율:  " },
	{ "Filter:  ", "필터:  " },
	{ "Aspect ratio:  ", "화면비:  " },
	{ "Custom aspect:  ", "사용자 지정 화면비:  " },
	{ "Custom aspect", "사용자 지정 화면비" },
	{ "Palette:  ", "팔레트:  " },
	{ "Reset", "리셋" },
	{ "Save", "저장" },
	{ "Load", "불러오기" },
	{ "Delete", "삭제" },
	{ "Rename", "이름 변경" },
	{ "Create Folder", "폴더 생성" },
	{ "File Manager", "파일 관리자" },
	{ "Options", "옵션" },
	{ "Video", "비디오" },
	{ "Audio", "오디오" }
};

struct DictEntry {
	const char* english;
	const char* korean;
	size_t en_len;
	size_t ko_display_len;
	bool is_prefix;
};

static const int dict_size = sizeof(translation_dict) / sizeof(translation_dict[0]);
static DictEntry sorted_dict[dict_size];
static bool dict_initialized = false;

static size_t utf8_display_len(const char* s)
{
	size_t len = 0;
	while (*s)
	{
		decode_utf8(s);
		len++;
	}
	return len;
}

static void initialize_dictionary()
{
	if (dict_initialized) return;

	// Build entries without permanently locking Hangul slots so all 105 slots
	// remain dynamically available for the active OSD screen and filenames.
	for (int i = 0; i < dict_size; i++)
	{
		sorted_dict[i].english = translation_dict[i].english;
		sorted_dict[i].korean = translation_dict[i].korean;
		sorted_dict[i].en_len = strlen(translation_dict[i].english);
		sorted_dict[i].ko_display_len = utf8_display_len(translation_dict[i].korean);
		char last = sorted_dict[i].en_len > 0 ? sorted_dict[i].english[sorted_dict[i].en_len - 1] : 0;
		sorted_dict[i].is_prefix = (last == ':' || last == '-' || last == ' ' || last == '(');
	}

	// Sort dictionary by english length descending (longest match first)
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

static inline bool is_trailing_menu_suffix(const char* p)
{
	while (*p == ' ' || (unsigned char)*p == 0x16 || (unsigned char)*p == 0x17)
	{
		p++;
	}
	return (*p == '\0');
}

static inline bool find_dict_match(const char* stripped, const DictEntry** out_entry, const char** out_remaining)
{
	if (!stripped[0]) return false;

	for (int i = 0; i < dict_size; i++)
	{
		const DictEntry& e = sorted_dict[i];
		if (strncasecmp(stripped, e.english, e.en_len) == 0)
		{
			const char* rem = stripped + e.en_len;
			if (e.is_prefix || is_trailing_menu_suffix(rem))
			{
				*out_entry = &e;
				*out_remaining = rem;
				return true;
			}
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
		dest = map_hangul_to_buffer(matched->korean, dest, dest_end);

		// Keep right-arrow (\x16) column aligned when Korean text is shorter than English
		if (remaining && *remaining)
		{
			if (strchr(remaining, '\x16') && matched->en_len > matched->ko_display_len)
			{
				size_t pad = matched->en_len - matched->ko_display_len;
				for (size_t p = 0; p < pad && dest < dest_end; p++)
					*dest++ = ' ';
			}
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



