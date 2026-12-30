#include "hands_math.hpp"
#include "weapon_hands/grip_pose.hpp"
#include "native_hand_geometry.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
using namespace NativeCameraMath;
unsigned checks=0;
void Check(bool value,const char* message){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Near(float a,float b){return std::fabs(a-b)<1e-5f;}
bool Near(Vec3 a,Vec3 b){return Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z);}
HandsIPC::Pose Pose(Vec3 position) {
    HandsIPC::Pose pose{};pose.orientation[3]=1;
    pose.position[0]=position.x;pose.position[1]=position.y;pose.position[2]=position.z;
    pose.flags=HandsIPC::kOrientation|HandsIPC::kPosition;return pose;
}
}
int main() {
    auto headReference=Pose({0,1.6f,0});headReference.flags=HandsIPC::kOrientation;
    Check(HandsMath::ValidHeadReference(headReference),"orientation-tracked finite head reference does not disable position-tracked wrists");
    Check(!HandsMath::ValidPose(headReference)&&headReference.flags==HandsIPC::kOrientation,"head reference policy does not fabricate position tracking or relax wrist validation");
    headReference.flags=0;Check(!HandsMath::ValidHeadReference(headReference),"untracked head reference rejected");
    headReference.flags=HandsIPC::kOrientation;headReference.position[0]=NAN;
    Check(!HandsMath::ValidHeadReference(headReference),"non-finite estimated head reference rejected");
    headReference=Pose({0,1.6f,0});headReference.orientation[3]=0;
    Check(!HandsMath::ValidHeadReference(headReference),"invalid head quaternion rejected");
    const float head[4]={0,0,0,1},position[3]={0,1.7f,0},leftEye[3]={-.032f,0,0},rightEye[3]={.032f,0,0};
    auto wrist=Pose({-.2f,1.3f,-.5f});Vec3 left{},right{},finger{};
    Check(HandsMath::EyePoint(wrist,0,{},head,position,leftEye,left),"left wrist projects");
    Check(HandsMath::EyePoint(wrist,0,{},head,position,rightEye,right),"right eye projects");
    Check(Near(left,{-.168f,-.4f,.5f})&&Near(right,{-.232f,-.4f,.5f}),"SDK eye offset is applied once with correct stereo disparity");
    Check(HandsMath::EyePoint(wrist,0,{.1f,0,0},head,position,leftEye,finger)&&Near(finger,Add(left,{0,0,.1f})),"fingers point along controller minus Z");
    Vec3 thumbLeft{},thumbRight{};
    Check(HandsMath::EyePoint(wrist,0,{0,-.05f,0},head,position,leftEye,thumbLeft)&&
          HandsMath::EyePoint(wrist,1,{0,.05f,0},head,position,leftEye,thumbRight)&&Near(thumbLeft,thumbRight)&&
          Near(thumbLeft.y,left.y+.05f),"mirrored thumbs both point toward controller up");
    const float s=std::sqrt(.5f),yaw[4]={0,s,0,s};
    const Quat rotation{0,s,0,s};const Vec3 translated{10,2,-7};
    const Vec3 headWorld=Add(translated,{0,1.7f,0});
    const Vec3 wristWorld=Add(headWorld,Rotate(rotation,{-.2f,-.4f,-.5f}));
    auto rotated=Pose(wristWorld);for(unsigned i=0;i<4;++i)rotated.orientation[i]=yaw[i];
    const float rotatedHeadPosition[3]={headWorld.x,headWorld.y,headWorld.z};
    Vec3 afterRotation{};
    Check(HandsMath::EyePoint(rotated,0,{.1f,0,0},yaw,rotatedHeadPosition,leftEye,afterRotation)&&Near(afterRotation,finger),
          "tracking origin translation and shared head/wrist yaw preserve physical hand placement");
    auto invalid=wrist;invalid.flags=HandsIPC::kOrientation;
    Check(!HandsMath::EyePoint(invalid,0,{},head,position,leftEye,left),"orientation-only wrist never creates a floating positional hand");
    invalid=wrist;invalid.orientation[3]=0;
    Check(!HandsMath::EyePoint(invalid,0,{},head,position,leftEye,left),"zero quaternion rejected");
    invalid=wrist;invalid.position[0]=std::numeric_limits<float>::quiet_NaN();
    Check(!HandsMath::EyePoint(invalid,0,{},head,position,leftEye,left),"NaN wrist rejected");
    Check(!HandsMath::EyePoint(wrist,2,{},head,position,leftEye,left),"unknown side rejected");
    NativeHandGeometry::Shape open{},closed{},mirrored{};
    Check(NativeHandGeometry::Fallback(0,0,0,open)&&NativeHandGeometry::Fallback(0,1,1,closed)&&
          NativeHandGeometry::Fallback(1,0,0,mirrored),"both procedural anatomical hands build");
    Check(!Near(open.finger[2].joint[3],closed.finger[2].joint[3]),"grip visibly bends the finger geometry");
    Check(Near(open.finger[0].joint[1].y,-mirrored.finger[0].joint[1].y),"left and right anatomy mirror thumbs");

    const DWORD pid=GetCurrentProcessId(),now=GetTickCount();
    HandsIPC::Producer producer,duplicate;HandsIPC::Consumer consumer;
    Check(producer.Open(pid)&&consumer.Open(pid),"PID-scoped producer and read-only consumer connect");
    Check(!duplicate.Open(pid),"a second writer cannot reset the active channel");
    HandsIPC::Frame output{};output.tick=777;
    Check(!consumer.Read(output,now)&&output.tick==777,"unpublished channel is rejected without altering output");
    HandsIPC::Frame frame{};frame.tick=now;frame.head=Pose({0,1.7f,0});frame.hands[0]=wrist;
    frame.present=frame.mounted=1;frame.sensorTime=12.5;frame.grip[0]=.75f;
    frame.linearVelocity[0][0]=1.25f;frame.linearVelocity[1][2]=-2.5f;frame.velocityValid[0]=frame.velocityValid[1]=1;
    producer.Publish(frame);
    Check(consumer.Read(output,now)&&output.tick==now&&output.sensorTime==12.5&&Near(output.grip[0],.75f),"seqlock round-trip preserves full pose timestamp and analog input");
    Check(output.velocityValid[0]&&output.velocityValid[1]&&Near(output.linearVelocity[0][0],1.25f)&&Near(output.linearVelocity[1][2],-2.5f),"v2 keeps both hand velocities with the same pose sequence");
    Check(!consumer.Read(output,now+HandsIPC::kFreshMs+1),"stale frame is rejected");
    Check(!consumer.Read(output,now-1),"future/wrapped negative-age frame is rejected");
    // The game consumes one packet after several host updates. A follow-through
    // must not replace the opening sample, even within the same Windows tick.
    HandsIPC::Releases releases;
    auto moving=frame;
    moving.hands[1]=Pose({.2f,1.3f,-.5f});
    moving.grip[1]=1;
    moving.tick=now+10;moving.sensorTime+=.010;
    moving.linearVelocity[0][0]=0;moving.linearVelocity[0][2]=-4;
    producer.Publish(moving);
    moving.grip[0]=.4f;moving.hands[0].position[2]=-.62f;
    moving.linearVelocity[0][2]=0;moving.sensorTime+=.008;
    producer.Publish(moving);
    moving.hands[0].position[2]=-.9f;moving.sensorTime+=.006;
    producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&Near(output.hands[0].position[2],-.9f)&&
        Near(releases.side[0].hand.position[2],-.62f)&&Near(releases.side[0].velocity.z,-4)&&
        !releases.side[1].tick,"release and live follow-through are coherent and independent per hand");
    moving.tick+=10;moving.sensorTime+=.010;moving.grip[1]=0;
    moving.hands[1].position[2]=-.56f;
    producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&Near(releases.side[1].velocity.z,-2.5f)&&
        Near(releases.side[0].velocity.z,-4),"second hand can release while the first edge is retained");
    for(unsigned h=0;h<2;++h) {
        NativeHandsKL2::VisualFrame view;
        view.recenterAck=0;view.controllerValid[h]=true;
        const auto old=h?Pose({.2f,1.3f,-.5f}):wrist;
        Check(NativeHandsMath::TrackedController(view.centre,view.trackingOrientation,old.orientation,
            old.position,output.head.position,h,100,view.controllerWrist[h]),"previous rendered controller");
        view.finalWrist[h]=view.controllerWrist[h];
        view.finalWrist[h].position.y+=2;
        const auto press=GripPose::Resolve(view,h,output);
        const auto thrown=GripPose::Resolve(view,h,output,releases.side[h]);
        Check(std::fabs(press.controller.position.x-(h?56.f:90.f))<.001f,"pickup uses current position");
        Check(thrown.captured&&std::fabs(thrown.controller.position.x-(h?56.f:62.f))<.001f&&
              std::fabs(thrown.wrist.position.y+38)<.001f,"release uses opening position with solved wrist offset");
        Check(Near(thrown.velocity.x,h?2.8375f:5.08f),"world direction and speed from the matching hand");
        for (float angle : {0.f, 1.57079633f, -1.57079633f, 3.14159265f}) {
            const Quat yaw{0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
            view.trackingOrientation=yaw;
            view.centre.basis={{0,0,1},{0,1,0},{1,0,0}};
            auto edge=releases.side[h];
            edge.velocity=Rotate(yaw,{0,0,-4});
            Check(NativeHandsMath::TrackedController(view.centre,yaw,edge.hand.orientation,
                edge.hand.position,edge.head.position,h,100,view.controllerWrist[h]),"turned grip");
            view.finalWrist[h]=view.controllerWrist[h];
            const auto turned=GripPose::Resolve(view,h,output,edge);
            Check(turned.captured&&Near(turned.velocity.z,5.08f)&&Near(turned.velocity.x,0),
                  "both grips throw forward through a turned tracking reference");
        }
        ++view.recenterAck;
        Check(!GripPose::Resolve(view,h,output,releases.side[h]).captured,"recenter invalidates previous pose");
    }
    moving.grip[1]=.8f;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&!releases.side[1].tick&&releases.side[0].tick,
          "a re-grip clears only that hand's edge");
    moving.hands[0].flags=0;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&!releases.side[0].tick,"lost tracking cancels an edge");
    ++moving.recenterAck;moving.grip[1]=0;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&!releases.side[1].tick,"recenter cancels active motion");
    moving.hands[0]=wrist;
    moving.grip[0]=moving.grip[1]=1;
    moving.tick+=12;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&releases.hold[0]&&releases.hold[1],"both grips have a hold identity");
    const auto beforeLoad=releases;
    moving.tick+=9600;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&releases.hold[0]==beforeLoad.hold[0]&&
          releases.hold[1]==beforeLoad.hold[1],"long load does not forget held grips");
    moving.grip[0]=0;moving.tick+=10;producer.Publish(moving);
    moving.grip[0]=1;moving.tick+=12;producer.Publish(moving);
    moving.tick+=400;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&!releases.side[0].tick&&
          releases.hold[0]!=beforeLoad.hold[0]&&releases.hold[1]==beforeLoad.hold[1],"re-grip during cutscene only retires that grip");
    moving.hands[1].flags=0;producer.Publish(moving);
    Check(consumer.Read(output,moving.tick,&releases)&&!releases.hold[1],"loss of tracking ends hold continuity");
    producer.Publish(frame);
    wchar_t name[96];HandsIPC::Name(name,96,pid);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    Check(mapping!=nullptr,"fixture opens mapping");
    auto* shared=static_cast<HandsIPC::Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::Shared)));
    Check(shared!=nullptr,"fixture maps channel");
    const LONG sequence=shared->sequence;InterlockedExchange(&shared->sequence,sequence|1);
    Check(!consumer.Read(output,now),"in-progress write cannot be read");
    InterlockedExchange(&shared->sequence,sequence);
    shared->version=HandsIPC::kVersion+1;
    Check(!consumer.Read(output,now),"mismatched protocol rejected");shared->version=HandsIPC::kVersion;
    shared->gamePid=pid+1;Check(!consumer.Read(output,now),"wrong game PID rejected");shared->gamePid=pid;
    UnmapViewOfFile(shared);CloseHandle(mapping);
    producer.Close();Check(!consumer.Read(output,now),"producer shutdown immediately invalidates retained consumer mapping");
    Check(producer.Open(pid),"same game can restart its host while consumer retains mapping");
    producer.Publish(frame);Check(consumer.Read(output,now),"restarted host resumes publishing");
    std::printf("6DOF hands: %u math, anatomy and IPC checks passed.\n",checks);return 0;
}
