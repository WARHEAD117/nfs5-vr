#ifndef NFS5_DX11_SCENE_SNAPSHOT_H
#define NFS5_DX11_SCENE_SNAPSHOT_H
/* Read-only bounded sampler for the hash-identified 32-bit NFS5 image.
 * No hooks, no writes into game memory, no scene calls and no recursive walks.
 * The host supplies a checked read callback and already knows its pass scope.
 * This is observation, NOT a restorable world snapshot or replay contract.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef int (*SceneRead)(void *context,uint32_t address,void *destination,size_t count);
enum { SCENE_MAIN_READY=1,SCENE_MIRROR_READY=2,SCENE_PRE_QUEUE_DRAIN=3,SCENE_POST_QUEUE_DRAIN=4,
       SCENE_PRE_WEATHER=5,SCENE_POST_WEATHER=6 };
typedef struct { uint32_t container,head,count,root,left,right;uint32_t valid; } SceneQueue;
typedef struct {
    uint32_t version,phase,complete,coherent;
    uint32_t frame_before,frame_after,owner,owner_after,view,owner_view,owner_view_after;
    uint32_t eagl,matrix,active_eagl,transform_stamp,view_mode,mirror_flag;
    uint32_t update_cursor,visibility_stamp,weather_clock[2],weather_object,weather_last_frame;
    uint32_t sky_object,sky_last_frame;
    uint32_t queue_manager,world_manager,visible_vector,visible_begin,visible_end,visible_capacity,visible_count;
    uint32_t matrix_bits[16],projection_bits[16],viewport_bits[4],camera_position_bits[6];
    uint32_t view_transform_bits[24];SceneQueue queues[7];
} SceneSnapshot;
static int sceneReadAt(SceneRead read,void *ctx,uint32_t base,uint32_t offset,void *out,size_t bytes){
    if(!base||offset>UINT32_MAX-base||bytes>UINT32_MAX-(base+offset))return 0;
    return read(ctx,base+offset,out,bytes)!=0;
}
static uint32_t sceneWord(SceneRead read,void *ctx,uint32_t base,uint32_t off,int *good){
    uint32_t value=0;if(!sceneReadAt(read,ctx,base,off,&value,4))*good=0;return value;
}
static int sceneSnapshotRead(SceneRead read,void *ctx,uint32_t view,unsigned phase,SceneSnapshot *out){
    if(!read||!out||phase<SCENE_MAIN_READY||phase>SCENE_POST_WEATHER)return 0;
    memset(out,0,sizeof(*out));out->version=1;out->phase=phase;int good=1;
    out->frame_before=sceneWord(read,ctx,0x606ac4,0,&good);
    out->owner=sceneWord(read,ctx,0x628130,0,&good);
    out->owner_view=sceneWord(read,ctx,out->owner,0x10,&good);
    out->view=view?view:out->owner_view;
    out->view_mode=sceneWord(read,ctx,out->view,0x12c,&good);
    out->eagl=sceneWord(read,ctx,out->view,0xc,&good);
    out->matrix=sceneWord(read,ctx,out->eagl,4,&good);
    out->transform_stamp=sceneWord(read,ctx,out->eagl,0x10,&good);
    uint32_t eagl_owner=sceneWord(read,ctx,0x69e0d4,0,&good);
    out->active_eagl=sceneWord(read,ctx,eagl_owner,0,&good);
    good&=sceneReadAt(read,ctx,out->matrix,0,out->matrix_bits,sizeof(out->matrix_bits));
    good&=sceneReadAt(read,ctx,out->eagl,0x148,out->projection_bits,sizeof(out->projection_bits));
    good&=sceneReadAt(read,ctx,out->eagl,0x1d8,out->viewport_bits,sizeof(out->viewport_bits));
    good&=sceneReadAt(read,ctx,out->view,0xb8,out->view_transform_bits,sizeof(out->view_transform_bits));
    good&=sceneReadAt(read,ctx,0x627e94,0,out->camera_position_bits,12);
    good&=sceneReadAt(read,ctx,0x627ea4,0,out->camera_position_bits+3,12);
    unsigned char flag=0;good&=sceneReadAt(read,ctx,0x627f43,0,&flag,1);out->mirror_flag=flag;
    out->update_cursor=sceneWord(read,ctx,0x628148,0,&good);
    out->visibility_stamp=sceneWord(read,ctx,0x628c4c,0,&good);
    good&=sceneReadAt(read,ctx,0x627e10,0,out->weather_clock,8);
    out->weather_object=sceneWord(read,ctx,0x627e08,0,&good);
    if(out->weather_object)out->weather_last_frame=sceneWord(read,ctx,out->weather_object,0,&good);
    out->sky_object=sceneWord(read,ctx,0x627e48,0,&good);
    if(out->sky_object)out->sky_last_frame=sceneWord(read,ctx,out->sky_object,0x5c,&good);
    out->queue_manager=sceneWord(read,ctx,out->owner,0x54,&good);
    for(unsigned i=0;i<7;i++){
        SceneQueue *q=&out->queues[i];int qgood=1;
        q->container=sceneWord(read,ctx,out->queue_manager,4+i*4,&qgood);
        q->head=sceneWord(read,ctx,q->container,0,&qgood);
        q->count=sceneWord(read,ctx,q->container,4,&qgood);
        q->root=sceneWord(read,ctx,q->head,4,&qgood);
        q->left=sceneWord(read,ctx,q->head,8,&qgood);
        q->right=sceneWord(read,ctx,q->head,12,&qgood);
        q->valid=qgood&&q->count<=1000000u;good&=q->valid;
    }
    out->world_manager=sceneWord(read,ctx,0x628bac,0,&good);
    out->visible_vector=sceneWord(read,ctx,out->world_manager,0xa4,&good);
    out->visible_begin=sceneWord(read,ctx,out->visible_vector,0,&good);
    out->visible_end=sceneWord(read,ctx,out->visible_vector,4,&good);
    out->visible_capacity=sceneWord(read,ctx,out->visible_vector,8,&good);
    if(out->visible_begin<=out->visible_end&&out->visible_end<=out->visible_capacity&&
       !((out->visible_end-out->visible_begin)&3u))out->visible_count=(out->visible_end-out->visible_begin)/4;
    else good=0;
    out->frame_after=sceneWord(read,ctx,0x606ac4,0,&good);
    out->owner_after=sceneWord(read,ctx,0x628130,0,&good);
    out->owner_view_after=sceneWord(read,ctx,out->owner_after,0x10,&good);
    out->complete=good!=0;
    out->coherent=out->complete&&out->frame_before==out->frame_after&&out->owner==out->owner_after&&
                  out->owner_view==out->owner_view_after&&out->owner_view==out->view&&out->active_eagl==out->eagl;
    return out->complete;
}
#endif
