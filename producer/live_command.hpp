// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "live_source.hpp"
#include "../backend/include/live_protocol.hpp"
namespace nfs5_live_source {
// Borrowed vertex/index addresses are valid only during synchronous Append.
// Root binds lifecycle query/epoch proof; no guessed source-to-owner join.
inline bool makeCommand(const Packet&p,const nfs5_live::Identity&owner,nfs5_live::Command&out)noexcept {
 out={};const auto&i=p.identity;
 if(!p.valid||p.version!=1||p.bytes!=sizeof(p)||!validOwner(i)||!i.producerSerial||!i.drawEvidence||
 owner.session!=i.runId||owner.ownerSerial!=i.ownerPass||owner.gameFrame!=i.frame||owner.thread!=i.thread||
 owner.phase!=i.phase||owner.context!=p.pose.context||owner.eagl!=p.pose.eagl||owner.matrixA!=p.pose.matrixA||
 !owner.query||!owner.epoch||!owner.view||!p.vertexCount||p.vertexCount>MaxVertices||!p.indexCount||p.indexCount>MaxIndices||
 p.indexCount%3||p.knownAttributes>15||
 (p.rawEffects==0&&p.effectsProof!=EffectsProof::LiteralNoEffects)||
 (p.rawEffects==8&&(p.effectsProof!=EffectsProof::OrderedMode2FilterPair||p.passOrdinal>1||p.expectedDepthWrite!=p.passOrdinal))||
 (p.rawEffects!=0&&p.rawEffects!=8))return false;
 for(unsigned n=0;n<p.indexCount;++n)if(p.indices[n]>=p.vertexCount)return false;
 out.owner=owner;out.programSerial=i.programSerial;out.producerSerial=i.producerSerial;out.drawEvidence=i.drawEvidence;
 out.tableProofId=i.tableProofId;out.queueSerial=i.queueSerial;out.object=i.object;out.item=i.item;
 out.program=i.program;out.argumentTable=i.argumentTable;out.producerNode=p.producerNode;
 out.attributeNode=p.attributeNode;out.passOrdinal=p.passOrdinal;out.vertexCount=p.vertexCount;out.indexCount=p.indexCount;
 out.knownAttributes=p.knownAttributes;out.rawEffects=p.rawEffects;
 out.effectProof=p.rawEffects?nfs5_live::Mode2AA0AF0MaterialOnly:nfs5_live::NoEffects;
 out.normalization=static_cast<std::uint32_t>(p.normalization);
 out.verticesAddress=reinterpret_cast<std::uintptr_t>(p.vertices);out.indicesAddress=reinterpret_cast<std::uintptr_t>(p.indices);
 std::memcpy(out.rawA,p.pose.a,64);std::memcpy(out.rawB,p.pose.b,64);std::memcpy(out.rawProjection,p.pose.projection,64);std::memcpy(out.viewport,p.pose.viewport,16);
 out.sourceNearBits=p.pose.nearBits;out.sourceFarBits=p.pose.farBits;out.depthScaleBits=p.pose.scaleBits;
 out.depthOffsetBits=p.pose.offsetBits;out.engineBiasBits=p.pose.biasBits;return true;
}
} // namespace nfs5_live_source
