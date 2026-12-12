// 无控制台窗口的 GUI 程序示例（标准 WinMain 入口）
#include <windows.h>
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    MessageBoxA(nullptr, "mycl -windows: GUI app works!", "mycl", MB_OK);
    return 0;
}
