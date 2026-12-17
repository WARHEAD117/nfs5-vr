// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// C++ port of pose_math.h (earlier OpenGL prototype, PSVR2-tested): XR head pose
// relative to the seated anchor -> NFS5 camera angles (0x627ECC, degrees: pitch,
// yaw, roll) and camera position offset (0x5CF620). NFS5 view = Rz(-roll) Ry(-yaw)
// Rx(-pitch) * car; XR forward is -Z, NFS5 forward +Z. test_game_pose.cpp checks
// this port against the original C header.
#include <cmath>

namespace game_pose {
struct Quat {float x=0,y=0,z=0,w=1;};
inline Quat mul(Quat a,Quat b){
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
inline Quat axis(int which,float radians){
    Quat q{0,0,0,std::cos(radians/2)};const float s=std::sin(radians/2);
    if(which==0)q.x=s;else if(which==1)q.y=s;else q.z=s;return q;
}
inline Quat gameQuaternion(const float angles[3]){
    const float rad=.017453292519943295f;
    return mul(mul(axis(0,angles[0]*rad),axis(1,angles[1]*rad)),axis(2,angles[2]*rad));
}
inline void gameAngles(Quat q,float angles[3]){
    const float r02=2*(q.x*q.z+q.w*q.y),r12=2*(q.y*q.z-q.w*q.x),r22=1-2*(q.x*q.x+q.y*q.y);
    const float r01=2*(q.x*q.y-q.w*q.z),r00=1-2*(q.y*q.y+q.z*q.z);
    const float yaw=std::asin(std::fmax(-1.f,std::fmin(1.f,r02)));float pitch,roll;
    if(std::fabs(r02)<.999999f){pitch=std::atan2(-r12,r22);roll=std::atan2(-r01,r00);}
    else{pitch=std::atan2(2*(q.y*q.z+q.w*q.x),1-2*(q.x*q.x+q.z*q.z));roll=0;}
    const float deg=57.29577951308232f;angles[0]=pitch*deg;angles[1]=yaw*deg;angles[2]=roll*deg;
}
inline void rotate(Quat q,const float v[3],float out[3]){
    const Quat p{v[0],v[1],v[2],0},conjugate{-q.x,-q.y,-q.z,q.w};
    const Quat r=mul(mul(q,p),conjugate);out[0]=r.x;out[1]=r.y;out[2]=r.z;
}
// head: seated-relative XR orientation; baseline: game angles before ownership.
inline void toGameAngles(Quat head,float centerYaw,const float baseline[3],float angles[3]){
    Quat relative=mul(axis(1,-centerYaw),head);
    relative.x=-relative.x;relative.y=-relative.y; // XR -Z forward vs NFS5 +Z forward
    gameAngles(mul(gameQuaternion(baseline),relative),angles);
}
inline void toGameOffset(const float position[3],const float center[3],float centerYaw,const float baseline[3],float out[3]){
    float delta[3],relative[3];for(int i=0;i<3;i++)delta[i]=position[i]-center[i];
    rotate(axis(1,-centerYaw),delta,relative);relative[2]=-relative[2];
    rotate(gameQuaternion(baseline),relative,out);
}
}
