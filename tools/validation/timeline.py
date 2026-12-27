"""Restricted OTIO pilot for XER projects. Reject unsupported edits explicitly."""
import json
import opentimelineio as otio
from pathlib import Path
import sys

S = otio.schema
T = otio.opentime.RationalTime
R = otio.opentime.TimeRange


def export(project):
    canvas = project["canvas"]
    rate = canvas["fps_num"] / canvas["fps_den"]
    timeline = S.Timeline(name="XER")
    timeline.metadata["xer_canvas"] = canvas
    transitions = {(t["from"],t["to"]):t for t in project.get("transitions",[])}
    warnings = []
    for idx, data in enumerate(project["tracks"]):
        track = S.Track(name=data["name"], kind="Audio" if data["kind"]=="audio" else "Video")
        timeline.tracks.append(track)
        end = 0
        previous = None
        for clip in sorted((c for c in project["clips"] if c["track"]==idx),
                           key=lambda c:c["timeline_start"]):
            if clip.get("rate",1)!=1:
                raise ValueError("Retime requires baking")
            start = clip["timeline_start"]
            gap = start-end
            if gap < -1e-7:
                raise ValueError("Overlapping clips require separate tracks")
            if gap > 1e-7:
                track.append(S.Gap(duration=T(gap*rate,rate)))
            tr = transitions.pop((previous,clip["id"]),None)
            if tr:
                if abs(gap)>1e-7:
                    raise ValueError("Transition over gap")
                half = T(tr["duration"]*rate/2, rate)
                track.append(S.Transition(name=tr["type"], transition_type=S.TransitionTypes.SMPTE_Dissolve,
                                          in_offset=half,out_offset=half))
            if clip.get("effects") or clip.get("keyframes"):
                warnings.append(clip["id"] + " effects/keyframes omitted")
            item = S.Clip(name=clip["id"],media_reference=S.ExternalReference(target_url=clip["source"]),
                          source_range=R(T(clip.get("in_point",0)*rate,rate),T(clip["duration"]*rate,rate)))
            track.append(item)
            previous = clip["id"]
            end = start+clip["duration"]
    if transitions:
        raise ValueError("Unmatched transition")
    return timeline,warnings


def restore(timeline):
    out = dict(version=2,canvas=dict(timeline.metadata["xer_canvas"]),tracks=[],clips=[],transitions=[])
    for idx,track in enumerate(timeline.tracks):
        out["tracks"].append(dict(kind=track.kind.lower(),name=track.name))
        for i,item in enumerate(track):
            if isinstance(item,S.Clip):
                out["clips"].append(dict(track=idx,id=item.name,source=item.media_reference.target_url,
                    timeline_start=item.range_in_parent().start_time.to_seconds(),
                    duration=item.duration().to_seconds(),in_point=item.source_range.start_time.to_seconds()))
            elif isinstance(item,S.Transition):
                out["transitions"].append({"from":track[i-1].name,"to":track[i+1].name,
                                           "type":item.name,"duration":item.duration().to_seconds()})
    return out


if __name__ == "__main__":
    if len(sys.argv)>1:
        source,dest = map(Path, sys.argv[1:])
        if source.suffix == ".otio":
            dest.write_text(json.dumps(restore(otio.adapters.read_from_file(str(source)))),encoding="utf8")
        else:
            result,issues = export(json.loads(source.read_text(encoding="utf8")))
            otio.adapters.write_to_file(result,str(dest))
            print(json.dumps(issues))
    else:
        project = dict(canvas=dict(width=1920,height=1080,fps_num=25,fps_den=1),
            tracks=[dict(kind="video",name="V1")],
            clips=[dict(track=0,id=str(i),source=str(i)+".mp4",timeline_start=1+i*2,
                        duration=2,in_point=1,effects=["blur"]) for i in range(2)],
            transitions=[{"from":"0","to":"1","duration":0.4,"type":"dissolve"}])
        timeline,issues = export(project)
        back = restore(otio.adapters.read_from_string(otio.adapters.write_to_string(timeline,"otio_json"),"otio_json"))
        assert back["transitions"] == project["transitions"] and len(issues)==2
        assert export(back)[0].duration().to_seconds() == timeline.duration().to_seconds() == 5
        print(json.dumps(dict(seconds=5,warnings=issues,transitions=back["transitions"])))
