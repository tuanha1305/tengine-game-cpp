# tools/scripts

Script CI/dev. Đã có: `size_report.py <build-dir> [--top N] [--max-so-mb N] [--max-exe-mb N] [--summary file]` — bảng Markdown kích thước binary/lib/pak lớn nhất (ghi `$GITHUB_STEP_SUMMARY` khi chạy trong Actions), trả mã lỗi khi vượt ngưỡng; CI gọi sau mỗi build (`ci.yml`). Chưa: memory report theo MemTag, format check.
