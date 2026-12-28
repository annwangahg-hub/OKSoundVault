#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdbool.h>
#include <tlhelp32.h>
__declspec(dllexport) const char OKSVDockVersion[]="OKSV-Dock-00000200";
typedef struct { int version; HWND main; int (*reg)(const char*,void*); void *(*get)(const char*); } Host;
typedef struct { ACCEL acc; const char *description; } Action;
static Action action={{0,0,0},"OKSoundVault: Toggle dock / restore standalone window"};
static void (*addDock)(HWND,const char*,const char*,bool);
static void (*removeDock)(HWND);
static void (*activateDock)(HWND);
static HINSTANCE instance;
static HWND panel,client,button;
static DWORD pid;
static WINDOWPLACEMENT original;
static LONG_PTR style,exstyle;
static const WCHAR cname[]=L"OKSoundVaultDock_01";
static int sx,sy,wide,tall;
static bool closing;
static bool valid(void){
 DWORD id=0;
 return client && GetWindowThreadProcessId(client,&id) && id==pid;
}
static BOOL CALLBACK findClient(HWND h,LPARAM unused){
 WCHAR title[80],path[1024];DWORD id,n=1024;
 if(!IsWindowVisible(h)||GetWindow(h,GW_OWNER)||!GetWindowTextW(h,title,80)||lstrcmpW(title,L"OKSoundVault"))return TRUE;
 GetWindowThreadProcessId(h,&id);
 HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,id);
 if(!p)return TRUE;
 BOOL ok=QueryFullProcessImageNameW(p,0,path,&n);CloseHandle(p);
 if(!ok)return TRUE;
 while(n && path[n-1]!=L'\\') --n;
 if(lstrcmpiW(path+n,L"OKSoundVault.exe"))return TRUE;
 client=h;pid=id;return FALSE;
}
static int scaled(int x){return MulDiv(x,GetDpiForWindow(panel),96);}
static int axis(int bar,int extent,int page,int pos){
 SCROLLINFO si={sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS,0,extent-1,(UINT)max(1,page),pos,0};
 return SetScrollInfo(panel,bar,&si,TRUE);
}
static void layout(void){
 static bool busy;
 if(busy||closing||!valid()||GetParent(client)!=panel)return;
 busy=true;
 RECT rc;int top=scaled(32);
 for(int i=0;i<3;++i){
  GetClientRect(panel,&rc);
  wide=max(scaled(1080),rc.right);tall=max(scaled(700),rc.bottom-top);
  sx=axis(SB_HORZ,wide,rc.right,sx);sy=axis(SB_VERT,tall,rc.bottom-top,sy);
 }
 SetWindowPos(button,HWND_TOP,0,0,max(1,rc.right),top,SWP_NOACTIVATE);
 SetWindowPos(client,HWND_BOTTOM,-sx,top-sy,wide,tall,SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
 busy=false;
}
static void restore(void){
 if(!valid()){client=NULL;return;}
 HWND h=client;
 if(GetParent(h)==panel){
  SetLastError(0);
  if(!SetParent(h,NULL)&&GetLastError())return;
 }
 SetWindowLongPtrW(h,GWL_STYLE,style);
 SetWindowLongPtrW(h,GWL_EXSTYLE,exstyle);
 SetWindowPos(h,NULL,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_NOZORDER|SWP_FRAMECHANGED|SWP_NOACTIVATE);
 SetWindowPlacement(h,&original);
 client=NULL;
}
static void finish(void){
 if(!panel||closing)return;
 closing=true;HWND h=panel;restore();
 if(client){closing=false;return;}
 KillTimer(h,1);removeDock(h);
 if(IsWindow(h))DestroyWindow(h);
 panel=NULL;closing=false;
}
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
 switch(m){
 case WM_CLOSE:finish();return 0;
 case WM_COMMAND:if((HWND)l==button){finish();return 0;}break;
 case WM_DESTROY:if(h==panel){restore();panel=NULL;}break;
 case WM_TIMER:if(!valid()||GetParent(client)!=panel)finish();return 0;
 case WM_SIZE:case WM_DPICHANGED_AFTERPARENT:if(h==panel)layout();break;
 case WM_HSCROLL:case WM_VSCROLL:{
  int bar=m==WM_VSCROLL?SB_VERT:SB_HORZ;
  SCROLLINFO info={sizeof(info),SIF_ALL};GetScrollInfo(h,bar,&info);
  int pos=info.nPos;
  switch(LOWORD(w)){
   case SB_THUMBTRACK:case SB_THUMBPOSITION:pos=info.nTrackPos;break;
   case SB_LINEUP:pos-=scaled(40);break;
   case SB_LINEDOWN:pos+=scaled(40);break;
   case SB_PAGEUP:pos-=info.nPage;break;
   case SB_PAGEDOWN:pos+=info.nPage;break;
   case SB_TOP:pos=0;break;case SB_BOTTOM:pos=info.nMax;break;
  }
  if(bar==SB_VERT)sy=pos;else sx=pos;layout();return 0;}
 case WM_MOUSEWHEEL:sy-=MulDiv(GET_WHEEL_DELTA_WPARAM(w),scaled(72),120);layout();return 0;
 }
 return DefWindowProcW(h,m,w,l);
}
static int (*regfn)(const char*,void*);
static ULONGLONG started,lastCheck;
static HANDLE launching;
static bool toggle(int cmd,int flag);
static void tick(void);
static void cancelLaunch(void){
 if(started&&regfn)regfn("-timer",tick);
 started=0;
 if(launching){CloseHandle(launching);launching=NULL;}
}
static void tick(void){
 ULONGLONG now=GetTickCount64();
 if(!started||now-lastCheck<150)return;
 lastCheck=now;client=NULL;EnumWindows(findClient,0);
 if(valid()&&IsWindowEnabled(client)&&!IsHungAppWindow(client)){
  cancelLaunch();toggle(action.acc.cmd,0);return;
 }
 if(now-started>30000||(launching&&WaitForSingleObject(launching,0)==WAIT_OBJECT_0)){
  cancelLaunch();MessageBoxW(NULL,L"没有找到可停靠的主窗口。请检查启动提示、程序路径和两边权限，再运行动作。",L"OKSoundVault",MB_OK);
 }
}
static bool alreadyRunning(void){
 HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
 if(snap==INVALID_HANDLE_VALUE)return true;
 PROCESSENTRY32W e={sizeof(e)};DWORD mine=0,current=0;bool found=false;
 ProcessIdToSessionId(GetCurrentProcessId(),&mine);
 if(Process32FirstW(snap,&e))do{
 if(!lstrcmpiW(e.szExeFile,L"OKSoundVault.exe")&&ProcessIdToSessionId(e.th32ProcessID,&current)&&current==mine){found=true;break;}
 }while(Process32NextW(snap,&e));
 CloseHandle(snap);return found;
}
static bool launch(void){
 static WCHAR path[4096],dir[4096];DWORD n=GetModuleFileNameW(instance,dir,4050);
 if(!n||n>=4050)return false;
 while(n&&dir[n-1]!=L'\\')--n;if(!n)return false;
 lstrcpyW(dir+n,L"OKSoundVault.path");
 HANDLE f=CreateFileW(dir,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
 if(f==INVALID_HANDLE_VALUE)return false;
 DWORD len=GetFileSize(f,NULL),got=0;
 BOOL ok=len>=36&&len<sizeof(path)&&!(len%2)&&ReadFile(f,path,len,&got,NULL)&&got==len;
 CloseHandle(f);if(!ok)return false;
 path[len/2]=0;n=lstrlenW(path);
 if(n!=len/2||path[1]!=L':'||path[2]!=L'\\')return false;
 while(n&&path[n-1]!=L'\\')--n;
 if(!n||lstrcmpiW(path+n,L"OKSoundVault.exe"))return false;
 lstrcpynW(dir,path,n+1);
 STARTUPINFOW si={sizeof(si)};PROCESS_INFORMATION pi={0};
 if(!CreateProcessW(path,NULL,NULL,NULL,FALSE,0,NULL,dir,&si,&pi))return false;
 CloseHandle(pi.hThread);launching=pi.hProcess;return true;
}
static bool toggle(int cmd,int flag){
 if(cmd!=action.acc.cmd)return false;
 if(started)return true;
 if(panel){finish();return true;}
 client=NULL;EnumWindows(findClient,0);
 if(!valid()){
  if(!alreadyRunning()&&!launch()){
   MessageBoxW(NULL,L"无法启动音效库。请打开新版 OKSoundVault，在帮助菜单重新安装到 REAPER。",L"OKSoundVault",MB_OK);return true;}
  started=GetTickCount64();lastCheck=0;
  if(!regfn("timer",tick)){cancelLaunch();MessageBoxW(NULL,L"请在音效库打开后再执行一次动作。",L"OKSoundVault",MB_OK);}
  return true;
 }
 original.length=sizeof(original);
 if(!GetWindowPlacement(client,&original)||IsHungAppWindow(client)||!IsWindowEnabled(client)||
 !AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),GetWindowDpiAwarenessContext(client))){
  MessageBoxW(NULL,L"请关闭弹窗，确认窗口响应正常且两个应用使用相同的 DPI 模式。",L"OKSoundVault",MB_OK);client=NULL;return true;
 }
 style=GetWindowLongPtrW(client,GWL_STYLE);exstyle=GetWindowLongPtrW(client,GWL_EXSTYLE);
 panel=CreateWindowExW(0,cname,L"OKSoundVault",WS_POPUP|WS_CLIPCHILDREN|WS_HSCROLL|WS_VSCROLL,0,0,1100,740,NULL,NULL,instance,NULL);
 if(!panel){client=NULL;return true;}
 button=CreateWindowW(L"BUTTON",L"OKSoundVault     ·     恢复独立窗口   ↗",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,0,0,300,30,panel,NULL,instance,NULL);
 sx=sy=0;addDock(panel,"OKSoundVault","OKSoundVault.Dock.1",true);
 if(!panel||!button){finish();return true;}
 if(IsZoomed(client)||IsIconic(client))ShowWindow(client,SW_RESTORE);
 SetLastError(0);
 if(!SetWindowLongPtrW(client,GWL_STYLE,(style&~(LONG_PTR)(WS_POPUP|WS_OVERLAPPEDWINDOW|WS_MAXIMIZE|WS_MINIMIZE))|WS_CHILD|WS_CLIPSIBLINGS) && GetLastError())goto failed;
 SetWindowLongPtrW(client,GWL_EXSTYLE,exstyle&~(LONG_PTR)WS_EX_APPWINDOW);
 SetParent(client,panel);
 if(GetParent(client)!=panel)goto failed;
 SetWindowPos(client,HWND_BOTTOM,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_FRAMECHANGED|SWP_NOACTIVATE);
 activateDock(panel);layout();SetTimer(panel,1,1000,NULL);return true;
failed:
 finish();MessageBoxW(NULL,L"无法停靠。请确认两个程序的权限和显示缩放一致。",L"OKSoundVault",MB_OK);return true;
}
__declspec(dllexport) int ReaperPluginEntry(HINSTANCE module,Host *host){
 if(!host){
  cancelLaunch();finish();
  if(regfn){regfn("-hookcommand",toggle);regfn("-gaccel",&action);}
  UnregisterClassW(cname,instance);return 0;
 }
 if(host->version!=0x20e||!host->get||!host->reg)return 0;
 instance=module;regfn=host->reg;
 addDock=host->get("DockWindowAddEx");removeDock=host->get("DockWindowRemove");activateDock=host->get("DockWindowActivate");
 if(!addDock||!removeDock||!activateDock)return 0;
 WNDCLASSW wc={0};wc.hInstance=module;wc.lpfnWndProc=proc;wc.lpszClassName=cname;wc.hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32512));
 if(!RegisterClassW(&wc))return 0;
 action.acc.cmd=(WORD)regfn("command_id","OKSOUNDVAULT_DOCK");
 if(action.acc.cmd && regfn("hookcommand",toggle)){
  if(regfn("gaccel",&action))return 1;
  regfn("-hookcommand",toggle);
 }
 UnregisterClassW(cname,instance);return 0;
}
