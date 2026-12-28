#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
 if(m==WM_TIMER){DestroyWindow(h);return 0;}
 if(m==WM_DESTROY){PostQuitMessage(0);return 0;}
 return DefWindowProcW(h,m,w,l);
}
void start(void){
 HINSTANCE inst=GetModuleHandleW(NULL);
 WNDCLASSW wc={0};wc.hInstance=inst;wc.lpfnWndProc=proc;wc.lpszClassName=L"OSV_Dock_Test_482631";
 RegisterClassW(&wc);
 HWND h=CreateWindowW(wc.lpszClassName,L"QA",WS_OVERLAPPEDWINDOW,0,0,1200,740,NULL,NULL,inst,NULL);
 if(!h)ExitProcess(1);
 SetTimer(h,1,20000,NULL);MSG msg;
 while(GetMessageW(&msg,NULL,0,0)>0)DispatchMessageW(&msg);
 ExitProcess(0);
}
