#include "AudioKinometPacket.h"

AudioKinometPacket::AudioKinometPacket(AudioVersion v, DataPacket* p) :KinometPacket(PacketType::AUDIO, this)
{
	this->Init();
	Version = v;
}
AudioKinometPacket::AudioKinometPacket(AudioVersion v, int sampleSize) :KinometPacket(PacketType::AUDIO, this)
{
	this->Init();
	Version = v;
	this->SampleSize = sampleSize;
}

AudioKinometPacket::AudioKinometPacket(AudioVersion v, KinometPacket* kp) :KinometPacket(PacketType::AUDIO, this)
{
	this->Init();
	Version = v;
}

// This is the one constructor every live audio codec (V0 through V6) actually
// calls from GetNextFrame(). It was missing a base-class initializer entirely
// (unlike its siblings below), so KinometPacket's default no-arg constructor
// ran instead -- which never sets `packetType` at all, leaving it
// indeterminate on every audio packet this engine produces. Nothing reads
// GetPacketType()/packetType today, so this had no observable effect, but
// it's exactly the kind of landmine that bites the moment someone adds
// packet-type dispatch. Passing nullptr (not `this`) to the DataPacket*
// parameter -- see DataPacket::DataPacket(DataPacket* p)'s own `p == nullptr`
// check -- avoids a related bug in the sibling constructors just below,
// which pass `this` there and so read this object's own FrameId/data/len
// through that pointer before they're initialized (self-referential read of
// indeterminate memory). Those sibling constructors aren't called from
// anywhere in the codebase today, so that bug is currently dormant too, but
// is left as-is here rather than guessing at a fix for genuinely dead code.
AudioKinometPacket::AudioKinometPacket(AudioVersion v, int SampleSSize, int frameId, int len, unsigned char* buf) :
	KinometPacket(PacketType::AUDIO, nullptr)
{
	this->Init();
	Version = v;
	this->SampleSize = SampleSSize;
	this->len = len;
	this->data = buf;
	this->FrameId = frameId;
}

AudioKinometPacket::AudioKinometPacket(AudioVersion v, int SampleSSize, int len, unsigned char* buf) :KinometPacket(PacketType::AUDIO, this)
{
	this->Init();
	Version = v;
	this->SampleSize = SampleSSize;
	this->len = len;
	this->data = buf;
}
AudioKinometPacket::AudioKinometPacket(AudioKinometPacket* srcp) :KinometPacket(PacketType::AUDIO, this)
{
	//assign to srcp

	this->data = srcp->data;
	this->FrameId = srcp->FrameId;
	this->len = srcp->len;
	this->olen = srcp->olen;
	this->tracked = srcp->tracked;
}
void AudioKinometPacket::Init()
{
	Version = AudioVersion::UNK;
	olen = 0;
	tracked = 0;
}