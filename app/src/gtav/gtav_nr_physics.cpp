#include "gtav_nr_physics.h"

namespace gtav::physics {

bool OctreeNext(PPCContext&, uint8_t*) { return false; }
bool OctreeFirst(PPCContext&, uint8_t*) { return false; }
bool TreeSegment(PPCContext&, uint8_t*) { return false; }
bool TreeSweptSphere(PPCContext&, uint8_t*) { return false; }
bool TreePreparedSegment(PPCContext&, uint8_t*) { return false; }
bool TreePreparedSweptSphere(PPCContext&, uint8_t*) { return false; }
bool BoxAgainstTree(PPCContext&, uint8_t*) { return false; }
bool SeeLeaf(PPCContext&, uint8_t*) { return false; }
bool PropagateImpulse(PPCContext&, uint8_t*) { return false; }
bool BoxAgainstBox(PPCContext&, uint8_t*) { return false; }

}  // namespace gtav::physics
