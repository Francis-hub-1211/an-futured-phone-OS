# AGENTS.md — quy tắc làm việc trong repo này

File này là chỉ dẫn thường trực cho mọi agent/người sửa repo. Đọc `HANDOFF.md` trước
khi sửa code; file này chỉ nói **quy trình sau khi sửa xong**.

## Quy trình bắt buộc sau MỖI thay đổi

Không kết thúc một lượt làm việc khi còn bước nào dưới đây chưa chạy (trừ khi người
dùng nói rõ "chỉ sửa, đừng commit").

1. **Build + test**

   ```bash
   ./build.sh
   ./build/mostest      # phải là "0 failure(s)"
   ```

   Build đỏ thì đọc lỗi đầu tiên, sửa nguyên nhân — không nới assert, không bỏ test.

2. **Commit** mọi thay đổi liên quan (kể cả file docs mới), theo kiểu message của
   `git log`: dòng đầu ngắn gọn nói *cái gì*, phần thân nói *vì sao*.

   ```bash
   git add -A
   git commit -m "…"
   ```

3. **Push lên GitHub** — nhánh `main`, remote `origin`
   (`https://github.com/Francis-hub-1211/an-futured-phone-OS.git`):

   ```bash
   git push origin main
   ```

   Kiểm lại bằng `git rev-list --left-right --count origin/main...HEAD` → phải là `0 0`.

4. **Log Discord** — hook `.git/hooks/post-commit` đã cài sẵn và tự chạy
   `tools/discord_notify.py --commit HEAD` sau mỗi commit, nên **không cần gọi tay**.
   Xác nhận nó thật sự gửi được: output của `git commit` phải có dòng

   ```
   discord_notify: sent N chars (HTTP 204)
   ```

   Nếu thiếu dòng đó: kiểm webhook (`.git/discord_webhook` hoặc `$DISCORD_WEBHOOK_URL`)
   và chạy lại `python tools/discord_notify.py --commit HEAD`. Không bao giờ commit
   webhook URL vào repo.

5. **Báo lại** trong câu trả lời cuối: hash commit, kết quả `push`, và kết quả gửi
   Discord (kèm mã HTTP). Nếu bước nào không chạy được thì nói rõ là chưa chạy.

## Quy tắc nội dung (nhắc lại, chi tiết ở `HANDOFF.md` §7)

- Không bịa địa chỉ phần cứng; thiếu dump thì ghi là thiếu.
- Không commit JAR của game bên thứ ba.
- Giữ code C/C++ freestanding: không thêm libc ngoài `src/core`.
- Host test **không** chứng minh phần cứng thật hoạt động — đừng viết như vậy.
- Không đổi định dạng blob Settings 29 byte tại chỗ; xem `docs/ARCHITECTURE_AUDIT.md` §6.4.
