#include "mos_i18n.h"

#include "mos_string.h"
#include "mos_types.h"

/* English key -> Vietnamese text. Keys are what mos_settings and friends
 * return; keep them exactly as the model spells them. */
static const char *const k_table[][2] = {
    /* groups */
    {"DISPLAY", "Màn hình"},
    {"SOUND", "Âm thanh"},
    {"STORAGE", "Bộ nhớ"},
    {"SECURITY", "Bảo mật"},
    {"SYSTEM", "Hệ thống"},
    /* display items */
    {"WALLPAPER", "Hình nền"},
    {"THEME", "Chủ đề"},
    {"FONT SIZE", "Cỡ chữ"},
    {"CLOCK", "Đồng hồ"},
    {"DATE", "Ngày tháng"},
    {"HOUR FORMAT", "Kiểu giờ"},
    {"SECONDS", "Hiện giây"},
    {"BRIGHTNESS", "Độ sáng"},
    {"SCREEN TIMEOUT", "Tự tắt màn hình"},
    /* sound */
    {"VOLUME", "Âm lượng"},
    {"RING VOLUME", "Âm lượng chuông"},
    {"NOTIFY VOLUME", "Âm lượng thông báo"},
    {"RINGTONE", "Nhạc chuông"},
    {"NOTIFY SOUND", "Âm báo"},
    {"SILENT MODE", "Im lặng"},
    /* storage */
    {"INTERNAL", "Bộ nhớ trong"},
    {"AVAILABLE", "Còn trống"},
    {"USED", "Đã dùng"},
    {"MEMORY CARD", "Thẻ nhớ"},
    /* security */
    {"DEVICE LOCK", "Khoá máy"},
    {"PIN CODE", "Mã PIN"},
    {"AUTO LOCK", "Tự khoá"},
    /* system */
    {"DEVICE NAME", "Tên máy"},
    {"OS VERSION", "Phiên bản"},
    {"HARDWARE", "Phần cứng"},
    {"SETTINGS STORE", "Lưu cài đặt"},
    {"RESET", "Đặt lại"},
    /* values */
    {"ON", "Bật"},
    {"OFF", "Tắt"},
    {"N/A", "Chưa có"},
    {"LARGE", "Lớn"},
    {"NORMAL", "Vừa"},
    {"24 HOUR", "24 giờ"},
    {"12 HOUR", "12 giờ"},
    {"SAVED", "Đã lưu"},
    {"RAM ONLY", "Chỉ trong RAM"},
    /* wallpapers */
    {"DUSK", "Ánh sáng"},
    {"GRID", "Chấm bi"},
    {"BANDS", "Cực quang"},
    {"PLAIN", "Trơn"},
    /* themes */
    {"S60 BLUE", "Xanh dương"},
    {"AMBER", "Hổ phách"},
    {"MINT", "Bạc hà"},
    {"MONO", "Đơn sắc"},
    /* hints */
    {"NO BACKLIGHT CONTROL IN THE PLATFORM", "Nền tảng chưa điều khiển được đèn nền."},
    {"NO IDLE TIMER IN THE PLATFORM", "Nền tảng chưa có bộ hẹn giờ tắt màn hình."},
    {"NO AUDIO DRIVER (board.Audio) YET", "Chưa có driver âm thanh (board.Audio)."},
    {"NOT IN THE OS YET: USE VOLUME", "OS chưa có mục này. Hãy dùng Âm lượng."},
    {"NO FLASH OR FILESYSTEM DRIVER YET", "Chưa có driver bộ nhớ flash và hệ thống tệp."},
    {"NO LOCK SCREEN OR SECURE STORE YET", "Chưa có màn hình khoá và kho bảo mật."},
    {"NO STORE HOOK: VALUES LIVE IN RAM", "Không có nơi lưu: cài đặt chỉ nằm trong RAM."},
    /* units (converter) */
    {"CM", "cm"},
    {"IN", "in"},
    {"KG", "kg"},
    {"LB", "lb"},
    {"C", "°C"},
    {"F", "°F"},
    {"ERR", "Lỗi"},
};

const char *mos_tr(const char *key)
{
    if (key == MOS_NULL) {
        return "";
    }
    for (int i = 0; i < MOS_ARRAY_LEN(k_table); i++) {
        if (mos_strcmp(k_table[i][0], key) == 0) {
            return k_table[i][1];
        }
    }
    return key;
}

static const char *const k_weekdays[7] = {"Chủ Nhật", "Thứ Hai", "Thứ Ba", "Thứ Tư",
                                          "Thứ Năm",  "Thứ Sáu", "Thứ Bảy"};
static const char *const k_weekdays_short[7] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};

const char *mos_tr_weekday(int wd)
{
    return (wd >= 0 && wd < 7) ? k_weekdays[wd] : "";
}

const char *mos_tr_weekday_short(int wd)
{
    return (wd >= 0 && wd < 7) ? k_weekdays_short[wd] : "";
}
