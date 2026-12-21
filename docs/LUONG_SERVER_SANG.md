# Lê Đình Sáng | Từ một socket TCP đến một trận đấu

Đọc theo một tình huống: A và B mở CLI, A tạo phòng, B vào phòng, cả hai ready, A bắt đầu. Hãy theo dấu ba đối tượng: **kết nối** nhận byte, **phòng** quản lý thành viên, **trận** quản lý vòng và deadline. Mỗi đối tượng có vòng đời riêng. B có thể rời phòng rồi tạo phòng mới trên cùng một kết nối.

## 1. Nhìn bộ nhớ trước khi đọc hàm

| Đối tượng | Dữ liệu cần nhìn trong debugger | Câu hỏi nó trả lời |
|---|---|---|
| `pr_app` | `clients[]`, `rooms[]`, `matches[]`, `db`, `hash_worker` | Server đang quản lý những ai, ở phòng nào, đang chơi trận nào? |
| `pr_client` | `fd`, `generation`, `user_id`, `room_index`, `parser`, `requests_head`, `tx.pending` | Kết nối này thuộc ai? Đang thiếu byte, chờ xử lý request hay chờ gửi phản hồi? |
| `pr_room` | mã phòng, state, members, role, ready | Ai là host? Đã đủ người để start chưa? |
| `pr_match` | `id`, `state`, `current`, `phase`, `deadline`, `totals` | Đang ở vòng nào? Còn nhận giá không? |

Mở [pr_server.h](../server/include/pr_server.h), [pr_room.h](../server/include/pr_room.h) và [pr_game.h](../server/include/pr_game.h). Trong mảng client, slot trống có fd âm. Khi slot được tái sử dụng, số generation mới giúp phân biệt hai lần kết nối.

## 2. Một vòng lặp phục vụ cả phòng

```mermaid
flowchart TD
    A["main: khởi tạo log, DB và hash worker"] --> B["socket → non-blocking → bind → listen"]
    B --> C["Flush log, cập nhật timer, DB, lưu trận và lời mời"]
    C --> D["process_requests cho từng client"]
    D --> E["Lập tập reads/writes và tính timeout"]
    E --> F["select chờ I/O hoặc hết thời gian"]
    F --> G["Kiểm tra deadline trận lần nữa"]
    G --> H["Client đọc được: read_client; ghi được: pr_tx_flush"]
    H --> I["Xử lý DB và hash worker nếu sẵn sàng"]
    I --> J["Listener sẵn sàng: accept, cấp slot và khởi tạo parser"]
    J --> C
```

Đọc [main.c](../server/src/main.c) từ `main()` đến `while (!stopping)`. Listener chỉ nhận **kết nối mới**. Mỗi lần accept thành công trả về một fd riêng để trao đổi với client đó. Server chỉ theo dõi khả năng ghi khi `tx.pending` khác 0. Socket non-blocking cho phép trả quyền điều khiển về vòng lặp khi chưa có thêm byte. Nếu hết timeout mà không có socket sẵn sàng, server vẫn chạy bước kiểm tra deadline.

## 3. Theo đúng một lệnh ping 42

| Thứ tự | Hàm | Quan sát |
|---|---|---|
| 1 | `read_client()` → `recv()` | Socket của A đọc được. TCP trả về một đoạn byte. |
| 2 | `pr_parser_feed()` | Parser riêng của A giữ phần frame chưa đủ. Đọc đủ header mới biết cần bao nhiêu byte payload. Một lần đọc cũng có thể chứa nhiều frame. |
| 3 | `on_request()` | Khi đủ frame, callback kiểm tra loại REQUEST, sao chép payload và ghi thời điểm nhận vào hàng đợi. |
| 4 | `process_requests()` | Ở lượt xử lý tiếp theo, server lấy request ra. Nhánh PR_PING kiểm tra payload dài 4 byte rồi trả lại giá trị 42. |
| 5 | `pr_reply()` → `pr_tx_frame()` | Tạo RESPONSE giữ request_id để client ghép đúng câu trả lời. Byte phản hồi được xếp vào tx của A. |
| 6 | `pr_tx_flush()` → `send()` | Khi select báo ghi được, server gửi. Nếu gửi được một phần, offset giữ vị trí gửi tiếp. |

Ba vùng nhớ dễ nhầm: **parser** giữ byte nhận dở, **requests_head** giữ yêu cầu hoàn chỉnh chờ xử lý, **tx** giữ byte phản hồi chờ gửi. Giới hạn hàng đợi, ngân sách I/O mỗi lượt và timeout cho frame dở giúp một client chậm không chiếm hết vòng lặp. Xem [protocol.c](../shared/src/protocol.c), [io.c](../shared/src/io.c) và [đặc tả frame](protocol.md).

## 4. Từ đăng nhập đến phòng chờ

Tất cả lệnh đi qua sáu bước của ping, nhưng bước 4 chọn handler theo opcode. REGISTER/LOGIN/LOGOUT đi vào [auth.c](../server/src/auth/auth.c). Server phối hợp PostgreSQL và worker kiểm tra mật khẩu. Khi xác thực thành công, các thao tác tiếp theo dùng user_id gắn với kết nối. Lịch sử, thống kê và mời người online đi vào [account_handler.c](../server/src/handlers/account_handler.c).

| Thao tác | Đường đi bên server | Kết quả nhìn thấy |
|---|---|---|
| A tạo phòng | `pr_room_handle → create_code → pr_room_add` | A có room_index, làm host và nhận mã phòng. |
| B nhập mã | `find_room → pr_room_add → pr_room_snapshot` | B nhận trạng thái phòng. `pr_room_broadcast` gửi ROOM_UPDATE đến thành viên. |
| A và B ready | `pr_room_ready → pr_room_broadcast` | Hai client nhìn thấy đội hình và trạng thái mới. |
| Người thứ 5 vào phòng chờ | `pr_room_add` | Người mới là SPECTATOR. Khi có slot PLAYER trống ở phòng chờ, phòng xét thứ tự vào FIFO. |
| Người mới vào khi trận đang chạy | `pr_game_snapshot_send → send_view` | Khán giả nhận GAME_SNAPSHOT để theo kịp trận hiện tại. |

RESPONSE trả lời một yêu cầu cụ thể. EVENT thông báo thay đổi cho các kết nối liên quan và có request_id bằng 0. Cả hai đều qua TX queue. Đọc [room_handler.c](../server/src/handlers/room_handler.c) cho đường đi request và [room.c](../server/src/game/room.c) cho quy tắc vai trò, ready, chuyển host.

## 5. Bắt đầu, nhận giá và tự chuyển vòng

1. A gửi START_GAME. `pr_game_start()` gọi `pr_room_can_start()`: phòng đang chờ, người gọi là host, có 2–4 PLAYER và tất cả PLAYER đã ready. Server trả status lỗi ngay nếu điều kiện chưa đạt.
2. Khi hợp lệ, server tạo match, gửi truy vấn sản phẩm bất đồng bộ và chuyển phòng sang IN_GAME. ACK thành công chứa match_id. Lúc này trận còn đang chuẩn bị.
3. Khi DB trả về, callback `prepared()` gọi `pr_game_prepare()`. Nếu dữ liệu hợp lệ, server phát GAME_STARTED và NEW_ROUND. Đây mới là thời điểm client có dữ liệu để hiển thị vòng đầu.
4. Khi nhận SUBMIT_GUESS, `pr_game_guess()` kiểm tra vai trò rồi gọi `pr_game_submit()` để kiểm tra trận, vòng, pha và deadline. Giá hợp lệ sau cùng thay thế giá và thời gian của lần gửi trước. Người gửi nhận ACK. Code hiện tại còn phát sự kiện giá vừa đoán cho các khán giả trong phòng.
5. `pr_game_wait()` chọn thời gian chờ đến mốc gần nhất, tối đa 0,1 giây. `pr_game_tick_all()` gọi `pr_game_advance()` cho từng trận. Hết hạn nhận giá thì tính điểm, cộng tổng và phát ROUND_RESULT. Với vòng chưa phải vòng cuối, sau thời gian hiển thị kết quả mới phát NEW_ROUND. Vòng cuối chuyển sang lưu trận.

Sáng phụ trách điều phối và thời điểm phát sự kiện. Tuấn phụ trách catalogue, giá đoán và điểm. Hùng nhận các sự kiện để cập nhật GUI. Hai file cần đọc song song là [engine.c](../server/src/game/engine.c) và [match.c](../server/src/game/match.c).

## 6. Kết quả, rời phòng và đóng kết nối

| Tình huống | Luồng xử lý |
|---|---|
| Hoàn tất vòng cuối | `finish → pr_persist_enqueue → pr_persist_tick` gửi công việc lưu. Khi có kết quả cuối cùng, `pr_game_persisted` phát GAME_OVER nếu lưu thành công hoặc GAME_SAVE_FAILED khi thất bại. Sau đó `pr_room_finish → pr_room_broadcast` đưa phòng về chờ. |
| B chủ động rời | PR_LEAVE_ROOM → ACK → `pr_room_detach`. B rời phòng, vẫn có thể dùng kết nối đó. |
| B đóng client hoặc mất kết nối | `read_client` phát hiện EOF/lỗi. Với EOF sạch, server có thể xử lý nốt request và gửi dữ liệu đang chờ. `pr_close_client` đóng fd, gọi `pr_room_detach`, dọn parser, request và TX. |
| Một PLAYER rời giữa trận | `pr_game_detached → pr_game_disconnect`. Từ 3 người còn 2 thì tiếp tục; từ 2 còn 1 thì đánh dấu ABORTED và chuyển sang lưu. Khán giả không được tính vào ngưỡng 2. |
| Phòng trở về chờ | Xét bổ sung PLAYER từ khán giả theo FIFO, xác định host và reset ready. |
| Dừng cả server | Tín hiệu dừng đặt cờ stopping. Sau vòng lặp, main đánh dấu shutdown, đóng client, dọn worker, DB, match, listener và log. |

Đọc [persist.c](../server/src/db/persist.c) ở ranh giới giữa kết thúc logic và xác nhận đã lưu. Trạng thái FINISHED trong bộ nhớ và thời điểm client nhận GAME_OVER là hai mốc khác nhau.

## 7. Dùng log và breakpoint để tự kiểm chứng

Bắt đầu từ lời gọi `pr_log_event("room_leave", ...)` trong room_handler.c, đối chiếu các tham số với [pr_log.h](../server/include/pr_log.h), rồi đọc [log.c](../server/src/log.c). connection_id nhận diện lần kết nối, request_id ghép request/response, room_code và match_id giúp lần theo phòng và trận. `pr_log_open`, `pr_log_flush` và `pr_log_close` tương ứng với khởi động, từng lượt vòng lặp và tắt server. Khi chạy bằng make run-server với cấu hình mặc định, xem log bằng `tail -f .local/server.jsonl`.

| Thử trên máy | Breakpoint trên server | Dấu hiệu bạn đã hiểu |
|---|---|---|
| Từ CLI nhập `ping 42` | read_client, on_request, pr_reply, pr_tx_flush | Chỉ ra lúc byte thành request và lúc phản hồi thực sự rời TX. |
| Hai client đã đăng nhập: create, join, thử start trước và sau khi cả hai ready | pr_room_can_start, pr_game_start, prepared | Giải thích tại sao start bị từ chối, rồi phân biệt ACK với NEW_ROUND. |
| Để hết giờ mà không gửi giá | pr_game_advance, event | Chỉ ra deadline và cờ khiến server phát ROUND_RESULT. |
| Thử rời trận khi còn 3 người rồi khi còn 2 người | pr_room_detach, pr_game_disconnect, pr_game_persisted | Dự đoán đúng khi nào trận tiếp tục, khi nào lưu trạng thái hủy. |

Để thử ping trên cùng máy: giữ server đang chạy, mở terminal khác và chạy `./build/pr_cli 127.0.0.1 6666 --interactive`, rồi nhập `ping 42`. Khi dừng ở breakpoint, thời gian thực vẫn trôi; nên kiểm tra hành vi deadline thêm một lượt chạy bình thường. Các kịch bản có sẵn để đọc tiếp: [transport](../tests/integration/test_transport.py), [phòng](../tests/integration/test_room.py), [trận](../tests/integration/test_game.py), [lưu kết quả](../tests/integration/test_history.py).
