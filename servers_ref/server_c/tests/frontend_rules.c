/* Compile production C core into this test TU to exercise its private validation/SQL primitives. */
#include "../src/modules/monitor/frontend_native.c"
#include <assert.h>
int main(void){
 context c={0};cJSON*conf=defaults(&c);assert(validate_config(&c,conf));
 const char*fields[]={"minSamples","windowMinutes","consecutiveWindows"};
 for(int i=0;i<3;i++){context t={0};cJSON*copy=keep(&t,cJSON_Duplicate(conf,1));cJSON_ReplaceItemInObjectCaseSensitive((cJSON*)at(copy,"alerts"),fields[i],cJSON_CreateString("20"));assert(!validate_config(&t,copy));assert(t.error==400);dispose(&t);}
 assert(!strcmp(origin(&c,"https://EXAMPLE.test:443"),"https://example.test"));assert(!*origin(&c,"https://example.test/private"));
 assert(!strcmp(decimal(&c,0.1000000000000001),"0.1000000000000001"));
 assert(!strcmp(decimal(&c,0.000001),"0.000001"));assert(!strcmp(decimal(&c,1000000),"1000000"));
 context nul={0};assert(parse(&nul,"{\"id\":\"a\\u0000b\"}")==NULL);assert(nul.error==400);dispose(&nul);
 context escaped={0};assert(parse(&escaped,"{\"text\":\"literal\\\\u0000\"}")!=NULL);assert(!escaped.error);dispose(&escaped);
 context optional={0};cJSON*event=object(&optional);string(event,"id","valid");number(event,"occurredAt",(double)millis());number(event,"updatedAt",(double)millis());string(event,"metric","INP");number(event,"value",200);string(event,"sampleClass","baseline");number(event,"sampleRate",1);string(event,"route","/test");string(event,"browser","Chrome");string(event,"device","desktop");
 const char*nullable[]={"action","requestId","traceId","status","pageSize","durationParts","attribution","capabilities"};for(int i=0;i<8;i++)cJSON_AddNullToObject(event,nullable[i]);assert(validate_event(&optional,event,millis()));cJSON*normalized=canonical_event(&optional,event);assert(!strcmp(sget(normalized,"action"),""));assert(nget(normalized,"status")==0);assert(cJSON_IsObject(at(normalized,"durationParts")));assert(cJSON_IsArray(at(normalized,"capabilities")));dispose(&optional);
 const char*queries[]={"{\"limit\":1001}","{\"hours\":4321}","{\"pageSize\":1001}","{\"metric\":\"FID\"}"};
 for(int i=0;i<4;i++){context t={0};query_params(&t,parse(&t,queries[i]),0);assert(t.error==400);dispose(&t);}
 context valid={0};cJSON*p=query_params(&valid,parse(&valid,"{\"limit\":1000,\"pageSize\":500}"),0);assert(!valid.error);assert(nget(p,"limit")==1000&&nget(p,"pageSize")==500);assert(strstr(filters(&valid,p),"{pageSize:UInt16}"));dispose(&valid);
 const char*threshold=quantile(&c,".75");assert(strstr(threshold,"pow(1.01"));assert(strstr(threshold,"ceil(count*.75)"));
 dispose(&c);puts("native C validation: strict config numbers, origins, query limits and 1% histogram SQL passed");return 0;
}
