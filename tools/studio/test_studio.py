"""Run from repo root with python -B -m unittest discover -s tools/studio -v."""
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import assist
import project
import render
import xer


def sample():
    return dict(version=2, canvas=dict(width=128, height=96, fps_num=25, fps_den=1),
                tracks=[dict(kind="video", name="V1")],
                clips=[dict(id="a", track=0, source_kind="color_matte", source_param="#113377",
                            timeline_start=0, in_point=0, duration=2, source="")])


class Studio(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name) / "Тест XER"
        self.dir.mkdir()
        self.edit = self.dir / "test.xerproj"
        self.db = self.dir / "jobs.sqlite"
        project.write(self.edit, sample())

    def test_ai_marker_copy(self):
        pred = self.dir/"events.json"
        project.write(pred, [dict(time=.25, confidence=.5),dict(time=1,confidence=.95)])
        dest = self.dir/"marked.xerproj"
        xer.run(["review-ai",str(self.edit),str(pred),str(dest)])
        self.assertEqual(project.read(dest)["markers"][0]["time"], .25)
        self.assertNotIn("markers",project.read(self.edit))
        with patch("xer.subprocess.Popen") as start:
            xer.run(["open",str(dest)])
            self.assertEqual(start.call_args.args[0][1:], ["--open",str(dest.resolve())])

    def test_sources(self):
        source = self.dir / "original"
        source.mkdir()
        (source/"clip.mov").write_bytes(b"media")
        data = sample()
        data["clips"] = [dict(id=str(i), track=0, source="original/clip.mov",
                              duration=1, timeline_start=1.04*i) for i in range(2)]
        edit = self.dir / "media.xerproj"
        project.write(edit, data)
        report = xer.run(["inspect", str(edit)])
        self.assertEqual(report["unique_bytes"], 5)
        self.assertEqual(report["short_gaps"][0]["frames"], 1)
        package = self.dir / "package"
        self.assertEqual(project.package(edit, package)["files"], 2)
        self.assertEqual(project.verify(package)["verified"], 2)
        self.assertFalse(project.inspect(project.load(package/"edit.xerproj"))["issues"])
        next((package/"media").iterdir()).write_bytes(b"changed")
        with self.assertRaises(ValueError):
            project.verify(package)
        replacement = self.dir/"new"
        source.rename(replacement)
        dest = self.dir/"fixed.xerproj"
        project.relink(edit, source, replacement, dest)
        self.assertTrue(project.inspect(project.load(edit))["issues"])
        self.assertFalse(project.inspect(project.load(dest))["issues"])
        self.assertEqual(len(project.compare(project.load(edit), project.load(dest))["clips"]), 2)

    def test_queue_restart_collision_retry(self):
        target = self.dir/"target.mp4"
        xer.run(["add", str(self.db), str(self.edit), str(target)])
        target.write_bytes(b"keep")
        with self.assertRaises(ValueError):
            xer.run(["work", str(self.db)])
        self.assertEqual(target.read_bytes(), b"keep")
        self.assertEqual(xer.run(["jobs", str(self.db)])[0]["state"], "failed")
        xer.run(["retry", str(self.db), "1"])
        self.assertEqual(xer.run(["jobs", str(self.db)])[0]["state"], "queued")

    def test_interrupted_publication(self):
        output = self.dir/"ready.mp4"
        db = render.database(self.db)
        self.addCleanup(db.close)
        render.add(db,self.edit,output,"master")
        with self.assertRaises(ValueError):
            render.add(db,self.edit,output,"draft")
        original = project.digest(self.edit)
        def interrupted():
            with db:
                db.execute("UPDATE jobs SET state='publishing',token='abc',result=?",
                           (json.dumps({"sha256":original}),))
        interrupted()
        self.assertEqual(render.recover(db,1)["state"],"queued")
        interrupted()
        output.write_bytes(b"unrelated")
        with self.assertRaises(ValueError):
            render.recover(db,1)
        self.assertEqual(output.read_bytes(), b"unrelated")
        output.write_bytes(self.edit.read_bytes())
        self.assertEqual(render.recover(db,1)["state"],"done")
        self.assertEqual(render.drain(db),{"completed":[]})

    def test_pinned_packages(self):
        exe = self.dir/"editor.exe"
        exe.write_bytes(b"binary")
        folder = self.dir/"assets"/"extensions"
        folder.mkdir(parents=True)
        plugin = folder/"demo.xexrj"
        plugin.write_bytes(b"old")
        with patch.object(render, "EDITOR",exe):
            xer.run(["add",str(self.db),str(self.edit),str(self.dir/"out.mp4"),"--pin"])
            plugin.write_bytes(b"new")
            with self.assertRaisesRegex(ValueError,"packaged extensions changed"):
                xer.run(["work",str(self.db)])
            self.assertFalse((self.dir/"out.mp4").exists())

    def test_two_workers(self):
        db = render.database(self.db)
        peer = render.database(self.db)
        self.addCleanup(db.close)
        self.addCleanup(peer.close)
        output = self.dir/"movie.mp4"
        render.add(db,self.edit,output,"draft")
        def encode(args, **kwargs):
            self.assertEqual(render.run(peer)["state"],"idle")
            if args[1] == "--export-draft":
                args[-1].write_bytes(b"demo")
                render.add(peer,self.edit,self.dir/"later.mp4","draft")
        with patch("render.runtime", return_value={}), patch("render.execute", side_effect=encode), patch("render.quality",return_value={"sha256":"fake"}):
            self.assertEqual(render.drain(db),{"completed":[1]})
        self.assertEqual([r["state"] for r in render.listing(peer)],["done","queued"])
        self.assertEqual(output.read_bytes(), b"demo")

    def test_changed_source(self):
        data = sample()
        src = self.dir / "clip.mov"
        src.write_bytes(b"first")
        data["clips"][0].update(source_kind="media", source=str(src))
        media = self.dir/"withmedia.xerproj"
        project.write(media, data)
        xer.run(["add", str(self.db), str(media), str(self.dir/"unsafe.mp4")])
        src.write_bytes(b"other")
        with self.assertRaisesRegex(ValueError, "Source changed"):
            xer.run(["work", str(self.db)])

    def test_tempo_and_events(self):
        tempo = self.dir/"tempo.json"
        project.write(tempo, [dict(time=0,bpm=120), dict(time=1,bpm=60)])
        out = self.dir/"grid.xerproj"
        self.assertEqual(assist.beats(self.edit, tempo, out)["added"], 3)
        self.assertEqual([m["time"] for m in project.read(out)["markers"]], [0,.5,1])
        log = self.dir/"live.jsonl"
        with patch("sys.stdin",io.StringIO("news\n/stop\n")):
            xer.live(log)
        output = self.dir/"news.xerproj"
        xer.run(["markers",str(self.edit),str(log),str(output)])
        self.assertEqual(project.read(output)["markers"][0]["name"], "news")
        merged = self.dir/"merged.xerproj"
        stats = assist.marked(out, merged, [dict(time=.5, name="Camera 2")])
        self.assertEqual(stats["merged"], 1)
        self.assertIn("Camera 2", project.read(merged)["markers"][1]["name"])

    def test_subtitles(self):
        path = self.dir/"sample.srt"
        path.write_text("1\n00:00:00,000 --> 00:00:00,100\nДлинная фраза\n\n2\n00:00:00,050 --> 00:00:02,000\nok", encoding="utf8")
        alerts = assist.captions(path)["review"]
        self.assertEqual([r["issues"] for r in alerts], [["speed"],["overlap"]])

    def test_vram(self):
        path = self.dir/"models.json"
        project.write(path, [dict(name="example", peak_mib=1536)])
        with patch("assist.subprocess.check_output",return_value="0, GPU, N/A, 8192\n1, GPU2, 2048, 4096"):
            report = xer.run(["models", str(path), "--gpu", "1"])
            self.assertEqual(report["device"]["index"], 1)
            self.assertEqual(len(report["fits"]), 1)
            with self.assertRaises(ValueError):
                xer.run(["models", str(path)])
        with patch("assist.subprocess.check_output",side_effect=OSError):
            self.assertEqual(xer.run(["models",str(path),"--free","1536"])["excluded"], ["example"])
            with self.assertRaises(RuntimeError):
                xer.run(["devices"])

    def test_models(self):
        path = self.dir/"models.json"
        project.write(path, [dict(name="small",peak_mib=512), dict(name="large",peak_mib=1024)])
        self.assertEqual(assist.select_model(path,1024,512)["excluded"], ["large"])
        preds = self.dir/"pred.json"
        project.write(preds,[dict(time=2,confidence=.1),dict(time=0,confidence=.99,lost=True),
                             dict(time=1,confidence=.99)])
        self.assertEqual([i["time"] for i in assist.confidence(preds)], [0,2])

    def test_extension_lock(self):
        root = render.ROOT/"tools/video_editor/assets/extensions_src"
        lock = self.dir/"lock.json"
        data = xer.run(["extensions", str(root), "--lock", str(lock)])
        self.assertIn("demo", data)
        xer.run(["extensions", str(root), "--check", str(lock)])
        lock.write_text("{}")
        with self.assertRaises(ValueError):
            xer.run(["extensions", str(root), "--check", str(lock)])

    @unittest.skipUnless(render.EDITOR.exists(), "Build video_editor first")
    def test_real_export(self):
        sizes = []
        for profile in ("master", "draft"):
            report = render.preflight(self.edit, self.dir/(profile+".mp4"), profile)
            self.assertEqual(report["duration"], 2)
            sizes.append(report["estimate_bytes"])
            xer.run(["add",str(self.db),str(self.edit),str(self.dir/(profile+".mp4")), "--profile",profile])
        self.assertGreater(sizes[0], sizes[1])
        self.edit.write_text("{}")
        for width in (128,64):
            job = xer.run(["work",str(self.db)])
            self.assertEqual(job["qc"]["width"],width)
        self.assertEqual(xer.run(["work",str(self.db)])["state"], "idle")
        movie = self.dir/"master.mp4"
        passport = xer.run(["passport",str(self.db),"1"])
        self.assertEqual(passport["qc"]["sha256"],project.digest(movie))
        self.assertNotIn(str(self.dir),str(passport))
        (self.dir/"draft.mp4").write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError,"modified"):
            xer.run(["passport",str(self.db),"2"])
        review = xer.review(movie, self.dir/"mobile")
        comments = self.dir/"notes.json"
        project.write(comments,dict(version=review["version"],notes=[dict(time=.25,name="Edit")]))
        restored = self.dir/"restored.xerproj"
        project.write(restored,sample())
        dest = self.dir/"annotated.xerproj"
        xer.notes(restored,movie,comments,dest,0)
        self.assertEqual(project.read(dest)["markers"][0]["time"], .25)
        with self.assertRaises(ValueError):
            xer.notes(restored,self.dir/"draft.mp4",comments,self.dir/"wrong.xerproj",0)
        assist.covers(movie,self.dir/"png",[.2,1])
        self.assertEqual(len(list((self.dir/"png").glob("*.png"))),2)
        with self.assertRaises(RuntimeError):
            render.execute([render.EDITOR,"--export",restored,restored])
        self.assertEqual(project.read(restored),sample())

    @unittest.skipUnless((render.BIN/"ffmpeg.exe").exists(), "Build FFmpeg tools first")
    def test_av(self):
        movie = self.dir/"black.mp4"
        render.execute([render.BIN/"ffmpeg","-nostdin","-v","error","-f","lavfi","-i","color=black:s=128x96:d=2",
                        "-f","lavfi","-i","anullsrc=r=48000:cl=stereo","-t","2","-c:v","libx264","-c:a","aac",movie])
        if render.EDITOR.exists():
            data = sample()
            data["clips"][0].update(source=str(movie), source_kind="media")
            edit = self.dir/"media.xerproj"
            project.write(edit, data)
            project.package(edit, self.dir/"package")
            moved = self.dir/"moved"
            (self.dir/"package").rename(moved)
            portable = moved/"edit.xerproj"
            preflight = render.execute([render.EDITOR, "--preflight", portable])
            self.assertTrue(json.loads(preflight.stdout)["ok"])
            original = project.digest(movie)
            with self.assertRaises(RuntimeError):
                render.execute([render.EDITOR, "--export", edit, movie])
            self.assertEqual(original, project.digest(movie))
            next((moved/"media").iterdir()).rename(moved/"missing.mp4")
            with self.assertRaisesRegex(RuntimeError, "Missing local media"):
                render.execute([render.EDITOR, "--preflight", portable])
        report = render.quality(movie,2)
        self.assertTrue(report["loudness"])
        self.assertTrue(any("black_start" in s for s in report["review"]))
        self.assertTrue(any("silence_start" in s for s in report["review"]))
        self.assertTrue(all(key["value"] == 0 for key in assist.envelope(movie)))

