#ifndef PORTAL_RETRACE_RAY_HLSL
#define PORTAL_RETRACE_RAY_HLSL

#include "include/common.hlsl"

struct PortalRetraceRayPayload
{
	int search_segment;
	bool found;
	float hit_distance;	
	int next_segment;
};

void TracePortalRetraceRay(RayDesc ray, inout PortalRetraceRayPayload payload, uint2 pixel_pos, bool use_level_geo)
{
	uint mask = 2;
	if (use_level_geo)
	{
		mask = 3;
	}

#if RT_DISPATCH_RAYS

	// The retrace is a recursive/secondary ray. It is launched from ray-generation scope and
	// searches for the first portal triangle that belongs to payload.search_segment.
	//
	// Policy notes:
	//  - Use ACCEPT_FIRST_HIT_AND_END_SEARCH + SKIP_CLOSEST_HIT so the PortalRetraceAnyhit
	//    runs per candidate and we stop at the first portal into search_segment.
	//  - The dedicated PortalRetraceAnyhit ignores non-matching portals (IgnoreHit) and lets
	//    matching portals auto-accept + end the search. Requires MaxTraceRecursionDepth >= 2.
	TraceRay(
		g_scene,
		RAY_FLAG_CULL_BACK_FACING_TRIANGLES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
		mask,
		RT_RETRACE_HITGROUP_INDEX, 0, RT_RETRACE_MISS_INDEX,
		ray, payload);

#elif RT_INLINE_RAYTRACING

    RayQuery<RAY_FLAG_CULL_BACK_FACING_TRIANGLES> ray_query;
	ray_query.TraceRayInline(
		g_scene,
		RAY_FLAG_CULL_BACK_FACING_TRIANGLES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
		mask,
		ray
	);

	while (ray_query.Proceed())
	{
		switch (ray_query.CandidateType())
		{
			case CANDIDATE_NON_OPAQUE_TRIANGLE:
			{
				uint instance_idx = ray_query.CandidateInstanceIndex();
				uint primitive_idx = ray_query.CandidatePrimitiveIndex();

				InstanceData instance_data = g_instance_data_buffer[instance_idx];
				RT_Triangle hit_triangle = GetHitTriangle(instance_data.triangle_buffer_idx, primitive_idx);
				float hit_distance = ray_query.CandidateTriangleRayT();

				// Only open-portal triangles (portal == true) are valid chain hops. A solid wall
				// is added to the portals mesh too; matching it would set next_segment = -1 and the
				// follow-up retrace for -1 would always fail, wrongly rejecting the surface.
				if (hit_triangle.portal && hit_triangle.segment == payload.search_segment)
				{
					payload.found = true;
					payload.hit_distance = hit_distance;
					payload.next_segment = hit_triangle.segment_adjacent;
					ray_query.CommitNonOpaqueTriangleHit();
				}

				break;
			}
		}
	}

#endif
}

// ------------------------------------------------------------------
// Dispatch-mode retrace search shaders.
//
// The search_segment check that the inline RayQuery loop performed above is the same
// logic that must run per-candidate in dispatch mode, so it lives here in a dedicated
// any-hit shader. PortalRetraceMiss keeps payload.found == false.
//
// These are registered in every raytracing pipeline alongside the primary/occlusion
// shaders and referenced via the retrace shader-table records.
// ------------------------------------------------------------------

#if RT_DISPATCH_RAYS

// Per-candidate retrace validation. If the candidate belongs to a different level sector
// than the ray started in, fire a reverse retrace ray and confirm it passes through a portal
// chain leading back to start_segment. Returns true if the hit is a valid visible surface.
//
// NOTE: this runs at ray-generation scope (TraceRay is not legal from an any-hit shader), so
// the hit point / back-direction are derived from the incoming ray + hit_distance rather than
// the WorldRay* / RayTCurrent intrinsics.
bool RetracePortalsValid(int start_segment, int hit_segment, RayDesc ray, float hit_distance, uint2 pixel_pos)
{
    if (!tweak.retrace_rays || start_segment == -1)
    {
        return true;
    }

    // First check if the hit triangle is part of the segment we started in.
    if (hit_segment == -1 || hit_segment == start_segment)
    {
        return true;
    }

    // Hit is in another segment: setup a retrace ray that starts at the hit location and
    // shoots back to the viewer. Uses the same math as the inline implementation.
    float3 newOrigin = ray.Origin + (ray.Direction * hit_distance);
    RayDesc retrace_ray;
    retrace_ray.Origin = newOrigin;
    retrace_ray.Direction = ray.Direction * -1.0;
    retrace_ray.TMin = 0.0;
    retrace_ray.TMax = hit_distance + 1.0;  // helps when the camera is close to a portal surface

    // Setup retrace to check if it passes through a portal that leads to segment hit.
    PortalRetraceRayPayload retrace_payload;
    retrace_payload.search_segment = hit_segment;
    retrace_payload.found = false;
    retrace_payload.hit_distance = RT_RAY_T_MAX;
    retrace_payload.next_segment = -1;

    TracePortalRetraceRay(retrace_ray, retrace_payload, pixel_pos, false);

    // Retrace did pass through portal that leads to where the hit happened.
    if (retrace_payload.found)
    {
        // Does that portal lead to where the player ship is?
        if (retrace_payload.next_segment != start_segment)
        {
            // If it does not, do one more retrace.
            retrace_payload.search_segment = retrace_payload.next_segment;
            retrace_payload.found = false;
            retrace_payload.hit_distance = RT_RAY_T_MAX;
            retrace_payload.next_segment = -1;

            TracePortalRetraceRay(retrace_ray, retrace_payload, pixel_pos, false);
            if (!retrace_payload.found)
            {
                // Failed second retrace, not valid hit.
                return false;
            }
        }
        return true;
    }

    return false;
}

[shader("anyhit")]
void PortalRetraceAnyhit(inout PortalRetraceRayPayload payload, in BuiltInTriangleIntersectionAttributes attr)
{
    uint instance_idx = InstanceIndex();
    uint primitive_idx = PrimitiveIndex();

    RT_Triangle hit_triangle = GetHitTriangle(g_instance_data_buffer[instance_idx].triangle_buffer_idx, primitive_idx);

    // Only open-portal triangles count as a valid retrace hop. A solid wall (portal == false)
    // is present in the portals mesh too; matching it would set next_segment = -1 and the
    // follow-up retrace for -1 would always fail, wrongly rejecting visible walls/briefing.
    if (hit_triangle.portal && hit_triangle.segment == payload.search_segment)
    {
        payload.found = true;
        payload.hit_distance = RayTCurrent();
        payload.next_segment = hit_triangle.segment_adjacent;

        // Returning normally (no IgnoreHit) + RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH
        // auto-accepts this candidate and ends the search. Be explicit that this is intended.
        AcceptHitAndEndSearch();
    }
    else
    {
        IgnoreHit();
    }
}

[shader("miss")]
void PortalRetraceMiss(inout PortalRetraceRayPayload payload)
{
    // payload.found stays false (miss => the reverse ray did not pass through a portal
    // into search_segment).
}

#endif /* RT_DISPATCH_RAYS */

#endif /* PORTAL_RETRACE_RAY_HLSL */
