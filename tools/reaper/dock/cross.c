#include "dock.c"
static void dock(HWND h,const char *a,const char*b,bool show){}
static void undock(HWND h){}
static int reg(const char *name,void *p){return lstrcmpA(name,"command_id")?1:42001;}
static void *get(const char *name){return lstrcmpA(name,"DockWindowAddEx")?(void*)undock:(void*)dock;}
#define check(expr,n) if(!(expr))ExitProcess(n)
void start(void){
 HINSTANCE inst=GetModuleHandleW(NULL);Host host={0x20e,0,reg,get};
 check(ReaperPluginEntry(inst,&host),1);
 HWND h=FindWindowW(L"OSV_Dock_Test_482631",L"QA");
 check(h,2);client=h;GetWindowThreadProcessId(h,&pid);check(pid!=GetCurrentProcessId(),12);style=GetWindowLongPtrW(h,GWL_STYLE);exstyle=GetWindowLongPtrW(h,GWL_EXSTYLE);
 original.length=sizeof(original);check(GetWindowPlacement(h,&original),3);
 panel=CreateWindowW(cname,L"test",WS_POPUP|WS_VSCROLL|WS_HSCROLL,0,0,800,400,NULL,NULL,inst,NULL);check(panel,4);
 button=CreateWindowW(L"BUTTON",L"restore",WS_CHILD,0,0,10,10,panel,NULL,inst,NULL);
 SetWindowLongPtrW(h,GWL_STYLE,WS_CHILD);SetParent(h,panel);layout();
 check(GetParent(h)==panel,5);check(tall>=scaled(700),6);
 SendMessageW(panel,WM_VSCROLL,SB_BOTTOM,0);check(sy>0,7);
 SendMessageW(panel,WM_HSCROLL,SB_RIGHT,0);check(sx>0,8);
 SendMessageW(panel,WM_VSCROLL,SB_TOP,0);check(sy==0,9);
 SendMessageW(panel,WM_CLOSE,0,0);check(!panel&&!client&&IsWindow(h)&&!GetParent(h),10);
 check(GetWindowLongPtrW(h,GWL_STYLE)==style,11);
 PostMessageW(h,WM_CLOSE,0,0);ReaperPluginEntry(inst,NULL);ExitProcess(0);
}

