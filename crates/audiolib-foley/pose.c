#include <windows.h>
#include "onnxruntime_c_api.h"
#include <stdlib.h>
typedef struct {
 HMODULE dll;
 const OrtApi *a;
 OrtEnv *env;
 OrtSession *s;
 OrtSessionOptions *opts;
 OrtMemoryInfo *mem;
 int32_t rgb[192*192*3];
} Pose;
void pose_close(Pose *p){
 if(!p)return;
 if(p->s)p->a->ReleaseSession(p->s);
 if(p->opts)p->a->ReleaseSessionOptions(p->opts);
 if(p->mem)p->a->ReleaseMemoryInfo(p->mem);
 if(p->env)p->a->ReleaseEnv(p->env);
 if(p->dll)FreeLibrary(p->dll);
 free(p);
}
#define CHECK(call) do { OrtStatus *err=p->a->call; if(err){p->a->ReleaseStatus(err);goto fail;} }while(0)
Pose *pose_open(const void *model,size_t len){
 Pose *p=calloc(1,sizeof(Pose));
 if(!p)return NULL;
 p->dll=LoadLibraryExW(L"onnxruntime.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!p->dll)goto fail;
 const OrtApiBase *(ORT_API_CALL *base)(void)=(void*)GetProcAddress(p->dll,"OrtGetApiBase");
 if(!base || !(p->a=base()->GetApi(12)))goto fail;
 CHECK(CreateEnv(ORT_LOGGING_LEVEL_ERROR,"Foley",&p->env));
 CHECK(CreateSessionOptions(&p->opts));
 CHECK(SetIntraOpNumThreads(p->opts,3));
 CHECK(CreateSessionFromArray(p->env,model,len,p->opts,&p->s));
 CHECK(CreateCpuMemoryInfo(OrtArenaAllocator,OrtMemTypeDefault,&p->mem));
 return p;
fail: pose_close(p);return NULL;
}
int pose_run(Pose *p,const unsigned char *rgb,float *out){
 const int64_t shape[]={1,192,192,3};
 const char *input="input",*output="output_0";
 OrtValue *in=NULL,*result=NULL;
 OrtTensorTypeAndShapeInfo *info=NULL;
 ONNXTensorElementDataType type;
 size_t count;
 void *data=NULL;
 int ok=0;
 for(size_t i=0;i<192*192*3;i++)p->rgb[i]=rgb[i];
 CHECK(CreateTensorWithDataAsOrtValue(p->mem,p->rgb,sizeof(p->rgb),shape,4,ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32,&in));
 const OrtValue *value=in;
 CHECK(Run(p->s,NULL,&input,&value,1,&output,1,&result));
 CHECK(GetTensorTypeAndShape(result,&info));
 CHECK(GetTensorShapeElementCount(info,&count));
 CHECK(GetTensorElementType(info,&type));
 if(count!=51||type!=ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)goto fail;
 CHECK(GetTensorMutableData(result,&data));
 memcpy(out,data,51*sizeof(float));ok=1;
fail:
 if(info)p->a->ReleaseTensorTypeAndShapeInfo(info);
 if(result)p->a->ReleaseValue(result);
 if(in)p->a->ReleaseValue(in);
 return ok;
}