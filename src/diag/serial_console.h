#ifndef SERIAL_CONSOLE_H
#define SERIAL_CONSOLE_H

// ============================================================================
// Lenh chan doan go qua Serial
// ============================================================================
//   =<token> — nap token cua kinh vao NVS (khong in ra), roi mo lai phien
//   v — trang thai phien WebSocket
//   p — gia lap mot luot giu nut 3 giay (P = 6 giay); go luc dang phat la cat ngang
//   b — nghe thu tieng bao loi
//   c — chup thu, do do net (khong gui di dau)
//   m — so sanh hai cach ghi khe I2S
//   t — thu loa bang song sin va do meo tieng
//   w — kiem tra duong mang: WiFi -> DNS -> TCP/TLS, roi in trang thai phien
//   s — quet song Wi-Fi
//   n — do nen nhieu khi camera bat va khi camera tat
//   h — gia lap 2 khung hazard mau (muc 2 trai, muc 3 giua) ra loa
//   H — kiem bang chon clip hazard + phat 3 ca bien (thieu huong, huong la, muc 1)
//   r — in bo nho con lai
//
// 🔴 Tung co them che do chinh net ong kinh ('f') chay vong lap o day.
// Da BO: vong do chi thoat khi co ky tu Serial moi, nen no CHAN LUON
// task audio — bam nut khong con tac dung, ma nhin ben ngoai thi giong het
// nhu thiet bi hong. Moi thu chay trong task do bat buoc phai co diem
// ket thuc, khong duoc cho vo han.
// ============================================================================

// Doc mot ky tu neu co va chay lenh tuong ung. Goi tu vong lap cua task audio.
void consolePoll();

// Ky tu dang cho la 'p' (gia lap bam nut)? Chi NHIN, khong lay ra — de
// playerPump() dung phat y nhu bam nut that, roi consolePoll() chay luot.
// Khong co no thi 'p' luc dang doc tin nhan bi hoan toi khi doc xong, va
// khong thu duoc nhanh `played` + `aborted`.
bool consolePressPending();

#endif  // SERIAL_CONSOLE_H
