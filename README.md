# Phi Đội Không Gian (Space Squadron)

Bài tập lớn môn **Thực hành Lập trình mạng**

Đề tài số 7

Ngôn ngữ: **C** 

## 📌 Giới thiệu

**Phi Đội Không Gian** là trò chơi trực tuyến nhiều người chơi theo mô hình **Client – Server**, viết bằng ngôn ngữ C với socket TCP. Người chơi chia thành các đội, điều khiển phi thuyền để tấn công đối phương. **Đội nào bị hạ hết phi thuyền trước sẽ thua.**

Trong trận, người chơi trả lời câu hỏi để mở rương kho báu, nhận coin, rồi dùng coin mua vũ khí, giáp và sửa tàu.

## 👥 Thành viên nhóm

| STT | Họ và tên            | MSSV | Vai trò |
|-----|----------------------|------|---------|
| 1   | Nguyễn Danh Khải     | 20235750 |     |
| 2   | Đinh Đức Mạnh        | 20235774 |     |
| 3   | Nguyễn Trọng Hoàng   | 20235725 |     |
| 4   | -                    | -        | -   |

## 🎮 Luật chơi

### Đội chơi
- Mỗi đội có **tối đa 3 người chơi**.
- Hai đội thách đấu nhau. Đội bị hạ toàn bộ phi thuyền trước sẽ thua.

### Chỉ số ban đầu của phi thuyền
| Thuộc tính | Giá trị |
|------------|---------|
| HP (sinh lực) | 1000 |
| Armor (giáp)  | 0 |
| Vũ khí mặc định | Pháo tự động 30mm, 50 viên, sát thương 10 điểm Dam/viên |

### Giới hạn trang bị (mỗi tàu)
- Tối đa **4 khẩu pháo**
- Tối đa **4 tên lửa**
- Tối đa **2 lớp giáp**

### Cơ chế sát thương
- Mỗi 1 điểm Dam làm giảm **1 điểm Armor** nếu tàu còn giáp.
- Khi hết giáp, mỗi 1 điểm Dam làm giảm **1 điểm HP**.
- Giáp có thể được thay thế.

### Rương kho báu
Rương xuất hiện ngẫu nhiên. Người chơi trả lời câu hỏi (trắc nghiệm hoặc trả lời ngắn) để mở. **Chỉ người trả lời đúng đầu tiên mới nhận được coin.**

| Loại rương | Phần thưởng |
|------------|-------------|
| 🥉 Rương đồng | 100 coin |
| 🥈 Rương bạc  | 500 coin |
| 🥇 Rương vàng | 2000 coin |

### Cửa hàng

**Vũ khí tấn công**
| Vật phẩm | Giá | Sát thương | Ghi chú |
|----------|-----|------------|---------|
| Đạn pháo tự động | 100 coin/1 thùng 50 viên | 10 Dam/viên | |
| Pháo laze | 1000 coin/1 khẩu | 100 Dam/phát | Cần nguồn cấp 100 coin/1 bộ cho phép 10 lần bắn |
| Tên lửa | 2000 coin/1 quả | 800 Dam/quả | |

**Trang bị phòng thủ**
| Vật phẩm | Giá | Armor |
|----------|-----|-------|
| Giáp cơ bản | 1000 coin | 500 |
| Giáp tăng cường | 2000 coin | 1500 |

**Dịch vụ**
| Dịch vụ | Giá |
|---------|-----|
| Sửa chữa tàu | 1 coin/1 HP |

## ✅ Danh sách chức năng & thang điểm 

### Phần 1: Hạ tầng mạng & quản lý
- [x] Xử lý truyền dòng – 1đ
- [x] Cài đặt cơ chế vào/ra socket trên server – 2đ
- [x] Đăng ký và quản lý tài khoản – 2đ
- [x] Đăng nhập và quản lý phiên – 2đ
- [x] Kiểm soát quyền truy cập – 2đ
- [x] Tạo đội chơi – 1đ
- [x] Xóa đội chơi – 1đ
- [x] Liệt kê danh sách đội chơi – 1đ
- [x] Liệt kê danh sách thành viên trong đội – 1đ
- [x] Yêu cầu tham gia một đội và phê duyệt – 2đ
- [x] Mời tham gia vào đội và phê duyệt – 2đ
- [x] Rời đội – 1đ
- [x] Xóa thành viên khỏi đội – 1đ

### Phần 2: Gameplay
- [x] Gửi/chấp nhận lời thách đấu – 2đ
- [x] Bắt đầu cuộc chơi – 1đ
- [x] Thả rương kho báu – 2đ
- [x] Mở rương kho báu – 2đ
- [x] Mua giáp trang bị – 2đ
- [x] Mua vũ khí trang bị – 4đ
- [x] Tấn công – 4đ
- [x] Sửa chữa tàu – 1đ
- [x] Xác định kết quả cuộc chơi – 1đ
- [x] Ghi log hoạt động – 1đ

## 🏗️ Kiến trúc

```
+-----------+                          +----------------------------------------+
|  Client 1 | <------ TCP Socket ----> |                 SERVER                 |
+-----------+                          |  main.c   : vong lap select(), nhan    |
+-----------+                          |             lenh va phan phoi xu ly    |
|  Client 2 | <----------------------> |  auth.c   : tai khoan, dang nhap       |
+-----------+                          |  team.c   : doi, yeu cau, loi moi,     |
     ...                               |             thach dau                  |
+-----------+                          |  match.c  : tran dau, phi thuyen       |
|  Client N | <----------------------> |  chest.c  : ruong kho bau, cau hoi     |
+-----------+                          |  logger.c : ghi log hoat dong          |
                                       +----------------------------------------+
```

- **Ngôn ngữ:** C (chuẩn C99)
- **Thư viện mạng:** POSIX Socket API (`socket`, `bind`, `listen`, `accept`, `send`, `recv`)
- **Giao thức:** TCP, giao thức tầng ứng dụng dạng văn bản tự định nghĩa (mỗi thông điệp 1 dòng, xem [`docs/protocol.md`](docs/protocol.md)). Phần đóng gói/tách thông điệp nằm ở `common/framing.c`
- **Xử lý đồng thời ở server:** I/O multiplexing bằng `select()` trong một luồng, timeout 1 giây để xử lý hết hạn yêu cầu và thả rương
- **Lưu trữ:** file văn bản: tài khoản `data/accounts.txt`, bộ câu hỏi `data/questions.txt`, log `logs/server.log`
- **Môi trường:** Linux (hoặc WSL), biên dịch bằng `gcc` + `Makefile`

## 📁 Cấu trúc thư mục

```
.
├── server/
│   ├── main.c        # Vòng lặp select(), phân phối lệnh, xử lý từng lệnh
│   ├── auth.c/.h     # Đăng ký, đăng nhập, đổi mật khẩu, thắng/thua
│   ├── team.c/.h     # Đội chơi, yêu cầu tham gia, lời mời, thách đấu
│   ├── match.c/.h    # Trận đấu và trạng thái phi thuyền
│   ├── chest.c/.h    # Rương kho báu và bộ câu hỏi
│   └── logger.c/.h   # Ghi log hoạt động (che mật khẩu)
├── client/main.c     # Client dòng lệnh (gõ HELP để xem lệnh)
├── common/
│   ├── protocol.h    # Hằng số đề bài và tên lệnh
│   └── framing.c/.h  # Xử lý truyền dòng TCP
├── data/questions.txt  # Bộ câu hỏi cho rương kho báu
├── docs/protocol.md  # Đặc tả giao thức
├── tests/            # Bộ kiểm thử tự động (Python)
├── logs/             # File log khi chạy server (không đưa lên git)
├── Makefile
└── README.md
```

## 🚀 Hướng dẫn build & chạy

Môi trường Linux (hoặc WSL). Chạy server từ thư mục gốc của project vì server đọc `data/` và ghi `logs/`.

```bash
make                        # Biên dịch server_bin và client_bin
./server_bin 9999           # Chạy server (mặc định cổng 9999)
./client_bin 127.0.0.1 9999 # Chạy client (gõ HELP để xem lệnh)
make test                   # Chạy toàn bộ kiểm thử dưới đây
```

| File | Nội dung |
|------|----------|
| `tests/test_all.py` | Một lượt chơi đầy đủ |
| `tests/test_bugs.py` | Hồi quy các lỗi đã sửa |
| `tests/test_spec.py` | Từng lệnh, mã lỗi, sự kiện theo `docs/protocol.md` (bản build có ASan/UBSan) |
| `tests/test_fuzz.py` | Nhiều bot chơi ngẫu nhiên, kiểm tra luật chơi sau mỗi bước (`[so_seed] [so_buoc]`) |
