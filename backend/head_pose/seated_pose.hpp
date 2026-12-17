#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstring>

namespace vr_dx11::pose {
struct Vector {double x=0,y=0,z=0;};
struct Quaternion {double x=0,y=0,z=0,w=1;};
struct Pose {Quaternion orientation{};Vector position{};};
// All input poses are in ONE OpenXR LOCAL space at the SAME predicted time.
// Pose must come from VIEW space for recenter, not a guessed average of eyes:
// runtime eye orientations can be canted. Eye poses are individual xrLocateViews.
class SeatedAnchor {
    double position_[3]{}, rotation_[3][3]{};
    bool valid_=false;
    static bool rotation(Quaternion q,double out[3][3]){
      double n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
      if(!std::isfinite(n)||n<.25||n>2.25)return false;
      double inv=1/std::sqrt(n);q.x*=inv;q.y*=inv;q.z*=inv;q.w*=inv;
      out[0][0]=1-2*(q.y*q.y+q.z*q.z);out[0][1]=2*(q.x*q.y-q.z*q.w);out[0][2]=2*(q.x*q.z+q.y*q.w);
      out[1][0]=2*(q.x*q.y+q.z*q.w);out[1][1]=1-2*(q.x*q.x+q.z*q.z);out[1][2]=2*(q.y*q.z-q.x*q.w);
      out[2][0]=2*(q.x*q.z-q.y*q.w);out[2][1]=2*(q.y*q.z+q.x*q.w);out[2][2]=1-2*(q.x*q.x+q.y*q.y);
      return true;
    }
    static Quaternion quaternion(const double r[3][3]){
      Quaternion q;const double trace=r[0][0]+r[1][1]+r[2][2];
      if(trace>0){double s=std::sqrt(trace+1)*2;q.w=.25*s;q.x=(r[2][1]-r[1][2])/s;q.y=(r[0][2]-r[2][0])/s;q.z=(r[1][0]-r[0][1])/s;}
      else if(r[0][0]>r[1][1]&&r[0][0]>r[2][2]){double s=std::sqrt(1+r[0][0]-r[1][1]-r[2][2])*2;q.w=(r[2][1]-r[1][2])/s;q.x=.25*s;q.y=(r[0][1]+r[1][0])/s;q.z=(r[0][2]+r[2][0])/s;}
      else if(r[1][1]>r[2][2]){double s=std::sqrt(1+r[1][1]-r[0][0]-r[2][2])*2;q.w=(r[0][2]-r[2][0])/s;q.x=(r[0][1]+r[1][0])/s;q.y=.25*s;q.z=(r[1][2]+r[2][1])/s;}
      else{double s=std::sqrt(1+r[2][2]-r[0][0]-r[1][1])*2;q.w=(r[1][0]-r[0][1])/s;q.x=(r[0][2]+r[2][0])/s;q.y=(r[1][2]+r[2][1])/s;q.z=.25*s;}
      return q;
    }
    static bool position(Vector p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&std::abs(p.x)<=1e5&&std::abs(p.y)<=1e5&&std::abs(p.z)<=1e5;}
public:
    bool valid()const{return valid_;}
    void invalidate(){valid_=false;}
    // Explicit seated recenter stores translation plus yaw. It leaves gravity
    // up intact instead of permanently baking a transient head tilt into car.
    // Failed recenter preserves the old anchor. Space-change events invalidate.
    bool recenter(Pose viewPose,bool orientationValid,bool positionValid){
      double r[3][3];if(!orientationValid||!positionValid||!position(viewPose.position)||!rotation(viewPose.orientation,r))return false;
      double flat=std::hypot(r[0][2],r[2][2]);if(flat<1e-4)return false;
      double yaw=std::atan2(r[0][2],r[2][2]),c=std::cos(yaw),s=std::sin(yaw);
      double next[3][3]={{c,0,s},{0,1,0},{-s,0,c}};
      std::memcpy(rotation_,next,sizeof(next));position_[0]=viewPose.position.x;position_[1]=viewPose.position.y;position_[2]=viewPose.position.z;valid_=true;return true;
    }
    // Camera-follow anchor: the full head pose that was written into the game camera.
    // Eyes located against it carry only the eye offset plus head motion since then.
    bool setFull(Pose viewPose){
      double r[3][3];if(!position(viewPose.position)||!rotation(viewPose.orientation,r))return false;
      std::memcpy(rotation_,r,sizeof(r));position_[0]=viewPose.position.x;position_[1]=viewPose.position.y;position_[2]=viewPose.position.z;valid_=true;return true;
    }
    // Head pose in this anchor's frame (XR axes, metres): R_a^T R_h and R_a^T (p_h - p_a).
    bool relativePose(Pose head,Pose&out)const{
      double h[3][3];if(!valid_||!position(head.position)||!rotation(head.orientation,h))return false;
      double r[3][3]{};const double d[3]={head.position.x-position_[0],head.position.y-position_[1],head.position.z-position_[2]};double p[3]{};
      for(unsigned i=0;i<3;i++){for(unsigned j=0;j<3;j++)for(unsigned k=0;k<3;k++)r[i][j]+=rotation_[k][i]*h[k][j];for(unsigned k=0;k<3;k++)p[i]+=rotation_[k][i]*d[k];}
      const Quaternion q=quaternion(r);
      out={q,{p[0],p[1],p[2]}};return std::isfinite(q.x)&&std::isfinite(q.y)&&std::isfinite(q.z)&&std::isfinite(q.w);
    }
    // A screen fixed in the room: `distance` metres straight ahead of the anchor (XR -Z), facing it.
    bool ahead(double distance,Pose&out)const{
      if(!valid_||!std::isfinite(distance))return false;const Quaternion q=quaternion(rotation_);
      out={q,{position_[0]-rotation_[0][2]*distance,position_[1]-rotation_[1][2]*distance,position_[2]-rotation_[2][2]*distance}};
      return std::isfinite(q.x)&&std::isfinite(q.y)&&std::isfinite(q.z)&&std::isfinite(q.w);
    }
    // Source and output camera coordinates both use +X right,+Y up,+Z forward.
    // XR poses use -Z forward and positions in meters. The explicit scale is
    // meters per native game unit; no unverified NFS unit default is hidden here.
    // C * R_eye^T * R_anchor * C, C * R_eye^T * (p_anchor-p_eye)/scale.
    bool eyeFromSource(Pose eyePose,bool orientationValid,bool positionValid,double metersPerGameUnit,float out[3][4])const{
      if(!out)return false;
      std::memset(out,0,12*sizeof(float));double eye[3][3];
      if(!valid_||!orientationValid||!positionValid||!position(eyePose.position)||!rotation(eyePose.orientation,eye)||
         !std::isfinite(metersPerGameUnit)||metersPerGameUnit<1e-4||metersPerGameUnit>1e4)return false;
      const double signs[3]={1,1,-1};
      const double delta[3]={position_[0]-eyePose.position.x,position_[1]-eyePose.position.y,position_[2]-eyePose.position.z};
      for(unsigned row=0;row<3;row++){
        for(unsigned col=0;col<3;col++){
          double v=0;for(unsigned k=0;k<3;k++)v+=eye[k][row]*rotation_[k][col];
          out[row][col]=static_cast<float>(signs[row]*v*signs[col]);
        }
        double t=0;for(unsigned k=0;k<3;k++)t+=eye[k][row]*delta[k];
        out[row][3]=static_cast<float>(signs[row]*t/metersPerGameUnit);
      }
      return true;
    }
};
}
