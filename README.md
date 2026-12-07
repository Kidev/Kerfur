# Kerfur
[Try it in your browser](https://kerfur.kidev.org)

[![meow](assets/kerfur.gif)](https://kerfur.kidev.org)

## Installing
Installer with updates:
- [Windows x64](https://github.com/Kidev/Kerfur/releases/latest/download/KerfurInstaller-Windows-x64.exe)
- [Windows arm64](https://github.com/Kidev/Kerfur/releases/latest/download/KerfurInstaller-Windows-arm64.exe)
- [Linux x64](https://github.com/Kidev/Kerfur/releases/latest/download/KerfurInstaller-Linux-x64)
- [Linux arm64](https://github.com/Kidev/Kerfur/releases/latest/download/KerfurInstaller-Linux-arm64) (Armv8.2 with dotprod, such as a Raspberry Pi 5; glibc 2.38 or newer)
- [Linux arm64 for a Raspberry Pi 4](https://github.com/Kidev/Kerfur/releases/latest/download/KerfurInstaller-Linux-arm64-rpi4) (any Armv8 CPU; glibc 2.38 or newer)

Application bundle for macOS:
- [macOS 15 arm64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-macos-15-arm64.tar.gz)

AppImage:
- [Linux x64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-linux-x64.AppImage)
- [Linux arm64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-linux-arm64.AppImage) (Armv8.2 with dotprod, such as a Raspberry Pi 5; glibc 2.38 or newer)
- [Linux arm64 for a Raspberry Pi 4](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-linux-arm64-rpi4.AppImage) (any Armv8 CPU; glibc 2.38 or newer)

Archive to extract:
- [Windows x64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-windows-x64.zip)
- [Windows arm64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-windows-arm64.zip)
- [Linux x64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-linux-x64.tar.gz)
- [Linux arm64](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-linux-arm64.tar.gz) (Armv8.2 with dotprod, such as a Raspberry Pi 5; glibc 2.38 or newer)
- [Linux arm64 for a Raspberry Pi 4](https://github.com/Kidev/Kerfur/releases/latest/download/Kerfur-linux-arm64-rpi4.tar.gz) (any Armv8 CPU; glibc 2.38 or newer)

## Using
`Tab` shows and hides the control panel. On a touch screen or with a mouse, holding a finger or the left button on the face for three seconds does the same, and the button at the top right of the panel hides it. `Esc` quits when the `allowEscapeShortcut` setting is on. In a browser it closes the tab, or goes back to the previous page when the browser refuses (a browser lets a script close only a tab with a single page in its history). While a text field or the skill editor has the keyboard, `Tab` and `Esc` go to it instead.

Started with `--light`, Kerfur loads no model, runs no skill and opens neither the camera nor the microphone. The face, the screen and the glow run as usual, and the panel shows only its Screen and Glow sections. In a browser, add `?light` to the address ([kerfur.kidev.org/?light](https://kerfur.kidev.org/?light)): the page then skips the model download and never reads the copy kept in the browser.

### Remote commands
On Linux, Kerfur takes commands on the Unix socket `kerfur.sock` in your runtime directory (`$XDG_RUNTIME_DIR`, usually `/run/user/1000`). Each command does what its button or key does on the face:

| Command | Same as |
|---|---|
| `meow` | a left click or a touch |
| `wink [seconds]` | holding the right button (1 second by default, 60 at most) |
| `greet` | the middle button |
| `angry` | the back button (mouse 4) |
| `anim` | the forward button (mouse 5) |
| `image` | the P key |
| `stream` | prints the state and the settings of the [stream](#streaming-the-camera) |
| `stream on`, `stream off` | the switch of *Stream* in the panel |
| `stream to <address>` | the address in *Stream* |
| `stream overlay on`, `stream overlay off` | *Draw what the models see* |
| `stream audio on`, `stream audio off` | *Send the microphone* |
| `help` | lists the commands |

As with a click, a command sent while the face is angry or shows an image only calms the face or puts the image away.

The socket accepts connections only from the user Kerfur runs as, on the same computer. To send a command from another computer, log in to Kerfur's computer with ssh as that user. Started with `--remote` as its first argument, the Kerfur executable sends the rest of its command line as one command, prints the reply and exits:
```console
kidev:~$ ssh kidev@kerfur /opt/Kerfur/Kerfur/Kerfur --remote wink 3
```

The exit status is 0 when Kerfur ran the command, 1 when it refused it, and 2 when no Kerfur answered. Any program that writes to a Unix socket works too. Send one command per line, and Kerfur answers each with `ok`, or with `error:` and the reason:
```console
kidev:~$ echo meow | socat - UNIX-CONNECT:$XDG_RUNTIME_DIR/kerfur.sock
ok
```

## Building
### Requirements
- Qt 6.12.0 or newer
- `make`, `cmake` and a C++ compiler (GCC, Clang or MSVC)
- A network connection: the build downloads `vcpkg`, and `emsdk` for the web build

### Build
Pass the Qt kit as `QT_ROOT_DIR`, version and architecture included:
```console
kidev:~$ make QT_ROOT_DIR=/opt/Qt/6.12.0/gcc_64
```

`make` alone works when `QT_ROOT_DIR` is set in the environment or exported by a `.env` file at the root of the repository.

### Make targets
- `make installer` builds an online installer that uses an FTP server as its CDN. It needs `CDN_UPLOAD_SOCKET`, `CDN_UPLOAD_USERNAME` and `CDN_UPLOAD_PASSWORD`, and uploads into a folder named after the build's OS and architecture, such as `Linux-arm64`.
- `make web` builds the WebAssembly version into `install/`.
- `make run-web` serves that build locally. Run `make web` first.
- `make upload-web` uploads the web build into a `Kerfur` folder on a web server. It needs `WASM_UPLOAD_SOCKET`, `WASM_UPLOAD_USERNAME` and `WASM_UPLOAD_PASSWORD`. The upload deletes nothing on the server and leaves its `assets/sounds/` and `assets/img/` folders as they are, so the [default sounds and images](#behaviour) you put there stay in place across updates.
- `make models` fetches the perception models, checks each against its SHA-256, and copies them into the application data directory, which a desktop build searches first.
- `make models-pi` and `make models-web` do the same for the Raspberry Pi and web profiles. `make models-pi` also fetches the `hailo` profile, the models compiled for the [Hailo accelerator](#hailo-accelerator). `make models-web` writes into `models/` in the source tree, and `make web` runs it and packs the result into the data file the page downloads ([`cmake/pack-web-models.sh`](cmake/pack-web-models.sh)).
- `make` bundles the `MODELS_PROFILE` profile (`desktop` by default, `pi` for a Pi) into `install/models`, so every archive, AppImage and installer made from that tree carries its models. With `MODELS_ACCELERATOR=hailo`, `make` also fetches the `hailo` profile, and `make installer` ships it as an optional component of its own. `MODELS_CACHE_DIR` (`~/.cache/kidev/Kerfur/models`) keeps the verified downloads, and a rebuild copies from it.

### Web build
The page ([`web/index.html`](web/index.html)) shows the application download, the model download and the start-up as three steps, each with its own progress bar. The two downloads run in parallel, and the application compiles while it arrives. Before the application starts, the page writes each model into `/models` in the WebAssembly file system.

The models are kept in the browser's IndexedDB under the SHA-256 of the data file. A later visit reads them from there, and a build with different models downloads them once and replaces the stored copy. A browser short on disk space may clear that storage, which costs one more download. Saving a person asks the browser to keep the site's storage from then on (Firefox shows a prompt for it), because people taught cannot be downloaded again. Clearing the site's data removes everything.

The build compresses every file with brotli for servers that send precompressed files. The data file is compressed once per set of models and kept in `MODELS_CACHE_DIR` under its SHA-256.

## Perception
Kerfur sees and hears with models provisioned separately from the binary, so it boots without a network. [`assets/models.json`](assets/models.json) is the manifest: it pins every file by SHA-256, and `make models` reads it. Every profile carries five vision stages, speech recognition and speaker recognition, which run on the CPU through OpenCV DNN and Whisper. The `pi` profile adds the same stages compiled for a Hailo-10H (see [Hailo accelerator](#hailo-accelerator)).

The face, the camera preview and the microphone run without the models. The control panel names a missing model in amber beside the picture and the level meter, and keeps red for a camera or microphone that cannot capture. A stage whose model file is missing is disabled and logged at start-up.

### Hailo accelerator
On a Raspberry Pi 5 with an AI HAT+ 2, the Hailo-10H runs pose estimation, face detection, face recognition, hand landmarks, held objects, facial expression and speech recognition. Palm detection and speaker recognition have no compiled model and stay on the CPU. The accelerator needs the `hailo-h10-all` package (HailoRT 5.1.1) and its own models. The Linux arm64 installer offers them as the *Models for the Hailo-10H* component, selected by default when `/dev/hailo0` exists; a source build gets them from `make models-pi`. The component has a version of its own, so an update downloads its 470 MB of models again only when one of them changes.

Kerfur loads `libkerfur-hailo.so` from the `lib` directory of the installation at start-up. Every stage runs on the CPU when the plugin, HailoRT or the device is missing, and the `kerfur.accelerator` log line says which. A stage whose compiled model is missing or fails to open runs its CPU model, and the other stages stay on the accelerator. `accelerator=cpu` in the `Perception` group of the settings file keeps every stage on the CPU.

Face recognition on the accelerator uses ArcFace instead of SFace. The two models' embeddings cannot be compared, so Kerfur embeds the gallery again on the first start and keeps the result in a separate cache (`identities-arcface_r50.json` beside `identities.json`). The *Identity* threshold is a cosine similarity for both models; its default of 0.363 is the SFace figure.

Speech recognition on the accelerator uses Whisper Base. It reports no confidence, so the speech view hides its confidence bar.

Held objects and expressions on the accelerator come from CLIP (LAION ViT-L/14), which compares a picture with phrases instead of choosing among the classes it was trained on. It replaces the COCO object detector and the expression model. Its answers come from [`assets/clip/vocabulary.json`](assets/clip/vocabulary.json). A held object is one of about 700 names, or an empty hand: a short list of things a hand carries, then the 1203 object categories of [LVIS](https://www.lvisdataset.org) ([`assets/clip/lvis_v1_categories.json`](assets/clip/lvis_v1_categories.json)) minus what a hand cannot hold. The vocabulary rules those out by WordNet kind (furniture, vehicles, clothing, large animals and so on) and by name. Names that mean the same thing, such as cup and mug, share one label, and their probabilities add up. An expression is one of the seven the expression model reports. The text half of CLIP runs once, offline, in full precision: after editing either file, run [`cmake/clip-labels.py`](cmake/clip-labels.py) (it needs `torch` and `open_clip_torch`) and commit the file it writes. CLIP takes about 70 ms a picture on the Hailo-10H, so it looks at one hand per pass, taking the hands in turn, and reads the expression of the largest face every second pass. The object threshold under *Vision > Confidence* is then the probability CLIP gives its answer.

### Camera
*Vision > Camera* chooses the camera, saved as a device id. With nothing chosen, Kerfur opens a front facing camera, otherwise the system default. When the chosen camera is unplugged, Kerfur falls back to that rule and switches back once the camera returns. The drop down below it sets the capture size, saved as `Perception/captureResolution` (1920x1080 by default); a camera without that size delivers the smallest one that covers it. A browser lists no capture modes, so a camera there delivers its own default size.

A Raspberry Pi camera module appears after the other cameras once `gstreamer1.0-libcamera` is installed. Kerfur captures it through GStreamer's `libcamerasrc`, which it loads at run time. Every size up to the sensor's 2x2 binned mode comes from that mode, which keeps the whole field of view: on a Camera Module 3 that is 2304x1296 at 30 frames a second, and the full 4608x2592 runs at 14. The sensor turns the picture of a module mounted upside down once the device tree says so: for a Camera Module 3 on the CAM/DISP 0 connector, put `camera_auto_detect=0` and `dtoverlay=imx708,cam0,rotation=0` in `/boot/firmware/config.txt` and reboot (the overlay's default, `rotation=180`, describes a module mounted the right way up).

*Vision > Analysis detail* sets the longer side the camera frame is reduced to before any model runs: 960 pixels by default, up to 1920. A face across the room or a hand at arm's length is a few dozen pixels wide after that reduction, so a larger frame is what makes them detectable. The cost grows faster than the size, and the panel prints it beside the update rate in milliseconds per pass.

*Vision > Preview detail* sets the size of the picture drawn on the panel, 960 pixels on the longer side by default. The preview costs a resample and a texture upload, and the analysis costs one inference chain per frame. The panel prints the size it draws at beside the size the camera delivers.

Both sizes stop at what the camera delivers. Sizes above it are dimmed in both drop downs, and a saved choice above it shows as the camera's own size until a larger camera is chosen. A small camera resolution in the panel is the first thing to fix when detection is unreliable.

*Vision > Update rate* is how often all of this happens, and it decides what Kerfur costs to leave running. One tick takes one frame, runs every model on it once and publishes one picture: six times a second by default, which is fast enough for an expression, a grip or somebody crossing a room. The camera format is chosen to cover that rate. A webcam offering sixty frames a second would otherwise have fifty-four of them decoded, converted and discarded.

The picture is held back until the pass measured on it returns, so the boxes are drawn on the frame they were measured on.

*Vision > Confidence* holds one threshold per stage, because each model scores on a scale of its own: the face detector (0.60 by default), a person from the pose model (0.40), a single body keypoint, which places the head and the wrists (0.40), the cosine similarity a face needs to a gallery sample to be named (0.363), the palm detector (0.55), the hand landmark model (0.50) and the object detector (0.35). Each moves in hundredths, by dragging or with the buttons on either side. Something shaped like a person, such as a coat on a hanger, stops counting as one once the person threshold is above the score the pose model gives it. *Tracking smoothing* filters small movements of the person followed and lets large ones through, so it steadies the eyes without slowing them when somebody moves. Between two positions the eyes glide continuously, at the display's frame rate.

*Vision > Read facial expressions* reads faces for one of seven expressions: angry, disgust, fearful, happy, neutral, sad or surprised (saved as `Perception/expressionEnabled`, off by default).

#### Placement and distance
The *Vision* section also says where the camera is: its height above the floor, its tilt (0 looks straight ahead, 90 straight up, negative values down), how far above the centre of the screen it sits, and its horizontal field of view. The screen is taken to tilt with the camera. The field of view defaults to the known figure of a Raspberry Pi camera module (66 degrees for a Camera Module 3, 102 for the wide one) and to 70 degrees for any other camera; set it when a camera of your own differs.

From these, Kerfur places every face in the room and prints how far away it is along the floor, with what the figure came from:

- `feet`: the ankles the pose model sees, projected onto the floor. The most accurate, and it needs the feet in shot.
- `height`: the face projected to the eye height of a person whose height is recorded (see [Adding someone](#adding-someone)). It needs the camera to look up or down at the face by at least 8 degrees.
- `eyes`: the distance between the eyes, against an average adult's 63 mm, corrected for a turned head. It works at any height, to within the spread of adult eye spacings.

A stranger with neither feet nor eyes in view is assumed to be 1.70 m tall. The eyes then turn from the centre of the screen towards the face, so somebody standing close is looked at from where the eyes are drawn rather than from the lens. The pupils go as far as they can for a face at the edge of the camera's view, which is as far as the eye's rim allows while at least one lit pixel of it stays around the pupil. Lens distortion is not modelled, so on a wide lens a face near the edge of the picture is placed a little too far out.

#### Watching for motion
With nobody in view for 30 seconds, Kerfur stops running the models and only compares frames with each other, twice a second. Each frame is reduced to a 128 pixel wide grey thumbnail (on a Pi camera module, from the luma plane alone, without converting the frame to colour) and compared with the first thumbnail taken after the models stopped. A change of exposure or of the room light, which moves every pixel at once, is subtracted first. In a lit room, a pixel counts as changed when it moves by 16 grey levels. A dark room spans far fewer levels, so the threshold shrinks in proportion to the contrast of the first thumbnail, down to 3. The second thumbnail measures the camera's noise, and the threshold stays three and a half standard deviations above it, so the gain a camera adds in the dark does not wake the models by itself. Once more than 1% of the picture has changed, the models run again; if they find nobody within 3 seconds, watching resumes and the current picture becomes the new reference. All four figures are in the *Vision* section, beside a readout of how much of the picture changed last. Turning off *Watch for motion when nobody is around* keeps the models running.

Kerfur sleeps while it watches: its eyes close and z's rise from the top right corner of the face.

### Streaming the camera
Kerfur can send what its camera sees and what its microphone hears to a media server on your network, such as the go2rtc server inside [Frigate](https://frigate.video). It encodes the picture in H.264 and the sound in AAC with ffmpeg, which has to be installed (`sudo apt install ffmpeg` on Raspberry Pi OS), and publishes them to an `rtsp://`, `rtsps://`, `rtmp://`, `rtmps://` or `srt://` address. Kerfur only sends: the server needs no access to Kerfur's computer.

The *Stream* section of the panel holds the switch, the address, and three settings:

- *Draw what the models see* draws the boxes, names, skeletons and held objects of the latest analysis pass over the picture, in the colours of the camera preview.
- *Send the microphone* adds the sound the microphone captures for speech recognition, at 16 kHz mono. The microphone listens only while *Hearing* is on, and the stream carries silence until then.
- *Frame rate* (10 frames a second by default) and *Picture size* (1280 pixels on the longer side by default) set what is encoded. The picture stays in the camera's proportions and is never enlarged.

Kerfur takes the picture before any model runs, so the stream works with the analysis turned down or off, as long as *Vision* has the camera open. It goes out as the camera sees the room, without the mirroring of the preview, and turns black while the camera delivers nothing. The status line under the switch says whether the stream is live and why it stopped. A stream that stops, because the server restarted or the network went away, starts again on its own after a pause that grows from 2 to 30 seconds.

The settings are kept in the `Stream` group of the settings file. The `Stream/encoder` key, unset by default, names an ffmpeg other than the one on the `PATH`. The Raspberry Pi 5 has no hardware H.264 encoder, so ffmpeg encodes in software, and a smaller picture or a lower frame rate leaves more of the processor to the models.

To receive the stream in Frigate, declare a go2rtc stream with an empty source, which accepts a stream pushed to it, and read it back as a camera:
```yaml
go2rtc:
  streams:
    kerfur:

cameras:
  kerfur:
    ffmpeg:
      inputs:
        - path: rtsp://127.0.0.1:8554/kerfur
          input_args: preset-rtsp-restream
          roles:
            - detect
            - record
```

Then point Kerfur at it, from the panel or from another computer:
```console
kidev:~$ ssh kidev@kerfur /opt/Kerfur/Kerfur/Kerfur --remote stream to rtsp://frigate.local:8554/kerfur
kidev:~$ ssh kidev@kerfur /opt/Kerfur/Kerfur/Kerfur --remote stream on
```

Home Assistant can switch the stream with two shell commands, given an ssh key that logs in to Kerfur's computer and a `known_hosts` entry for it:
```yaml
shell_command:
  kerfur_stream_on: ssh -i /config/.ssh/kerfur kidev@kerfur /opt/Kerfur/Kerfur/Kerfur --remote stream on
  kerfur_stream_off: ssh -i /config/.ssh/kerfur kidev@kerfur /opt/Kerfur/Kerfur/Kerfur --remote stream off
```

A stream left on when Kerfur quits starts again with Kerfur.

### Knowing people
Kerfur ships with an empty gallery. Every profile carries the two models that learn a person (face recognition and speaker recognition), and people are taught from the control panel.

#### Adding someone
*Add a person* in the *People* section opens the form. Give a name, a title, a rank and optionally a height in metres, stage a photo (*Take from camera*, or *Choose a picture*) and a voice (*Use last sentence*, or *Choose a recording*), and press *Save person*. After the save the form stays open as that person's edit form. Each save adds what was staged to that person as one more sample. Adding samples of the same person in other light, from another angle or in a noisier room makes them easier to recognise: every sample is enrolled on its own, and the closest one decides. Each person keeps up to ten pictures and ten recordings, the oldest dropped first.

Each person is listed as a card with their newest photo, their title, and their rank and sample counts. *Edit* opens the form on that person: it changes the title, the rank and the height and adds whatever is staged, and a save with nothing staged changes only those. The red cross on the card deletes the person. Pressing the card opens it on every photo and every recording. Each recording plays from its own button, each sample has a red cross that deletes that sample alone, and *Delete all* deletes every photo or every recording. A person left with no sample is forgotten. A red cross acts on the second press.

Both recognisers re-enrol as soon as a person is saved or changed. Everything taught is kept in `identities/` under the application data directory (`~/.local/share/kidev/Kerfur/identities` on Linux) and read back on the next start. The web build keeps that directory in the browser's IndexedDB, where it survives a reload and stays in the browser. Embeddings are cached against a hash of each file, so a new sample costs one inference and a restart costs none.

Pictures are re-encoded as PNG at most 1920 pixels on the longer side, which also drops the original's metadata. A sentence used as a voice is stored as 16 bit WAV and has to last at least two seconds; a shorter one measures the room more than the speaker, so Kerfur puts no name to it. The web build decodes a recording in any format the browser plays and stores it as WAV.

#### Rank and title
The rank decides and the title is what the interface prints. A person reads as "trusted" on screen while their rank does the deciding, and the panel spells out each decision ("owner, may command"). A record without a title shows its rank in words.

The rank decides two things. When several people are in the room, Kerfur's eyes follow the highest ranked one. An utterance acts on the world only when its voice is rank 0. Everybody is heard, transcribed, identified and shown, and when several people speak at once the higher ranked one is answered first. A command from anybody else is reported as refused, so a declined command and an unheard one look different.

#### The gallery format
The directory holds an `ids.json` and the files it names:

```json
{
    "kidev": {
        "name": "kidev",
        "faces": ["faces/kidev-1.png", "faces/kidev-2.png"],
        "voices": ["voices/kidev-1.wav"],
        "priority": 0,
        "title": "owner",
        "height": 1.82
    }
}
```

- `faces`: photographs with one face each, reasonably lit
- `voices`: recordings of the person speaking alone, a few seconds each
- `priority`: the rank, zero being the top
- `title`: what the interface calls them ("owner", "trusted", anything)
- `height`: standing height in metres, between 0.5 and 2.5, used to tell how far away they are; optional

Paths are relative to the manifest, so the directory copies to another machine as it is; an absolute path is left alone. Either kind of sample works alone: a person with only photographs is recognised by sight. A single `face` or `voice` string, as older manifests write, is read as the first sample of that kind.

A gallery written by hand or copied from another machine is read from the `Paths/identitiesPath` setting, unset by default. When set, that gallery is read first and the panel's records override it id by id; the panel lists and changes only its own records. A hand-written gallery may skip the manifest, in which case files are matched by stem and everybody is unranked. The panel refuses to rewrite an `ids.json` edited by hand into the list or `identities` form.

When a voice is recognised while that person's face is in shot, the camera preview draws the sentence over their head, bordered in the colour of their face box. The two are matched by name, which holds because one manifest enrols both galleries. A recognised speaker who is out of shot gets no caption; the transcript is in the hearing panel either way.

### Face
The face is a picture of 128x82 pixels drawn as an LED panel. The picture is as large as the screen allows with square pixels, and centred: on a 1280x720 screen it fills the height at 1124 pixels wide, and the 78 pixels on either side show unlit LEDs. *Screen > Pixel density* splits every pixel of the picture into more LEDs. The picture keeps its proportions on any screen, the browser window of the web build included.

It blinks at a random moment every 4 to 10 seconds, each time with the eyes closed for 100 to 200 milliseconds. After a wait of 9 seconds or more, it blinks twice half the time. It also blinks when its eyes go back to the centre after the person followed has left, and the next wait counts from that blink. It meows when it is touched or clicked. The middle mouse button shows the pleased face of a greeting, and the right one closes one eye, picked at random, for as long as it is held. The back button (mouse 4) makes the face angry, with the angry sound playing over and over, until the next click or touch. The forward button (mouse 5) plays the blink loop once with the mouth opening partway through. The pupils are the holes in the open eyes and move inside the rims, towards the person followed or the mouse pointer.

The P key shows one of your [images](#behaviour) in place of the face, picked at random and never the same one twice in a row while there are several. The image is drawn on the same LEDs as the face. Each LED takes the colour of the part of the image it covers, and the image keeps its proportions, centred on the panel. *Screen > Image pixel density* sets how many LEDs cover each pixel of the face picture while an image is shown (4 by default, against 1 for the face), so the image keeps more of its detail, and the screen goes back to *Pixel density* once the face returns. A click or a touch on the face puts the image away.

### Behaviour
Kerfur meows when it hears its name. The match accepts the spellings an English model writes for the French, American and British pronunciations ("Kerfur", "care fear", "Curfer", "Kerfa" and others), and whole words only, so "careful" and "kerfuffle" leave it quiet.

Kerfur also greets somebody from the gallery who comes back after 8 hours out of sight, and anybody it recognises for the first time, with a pleased face and a meow sound. Time asleep counts four times over, so two hours of watching for motion are worth the full eight. Time with Kerfur closed counts once. The absences are kept in the `Greetings` group of the settings file, and a restart keeps track of everybody seen within those 8 hours.

Kerfur ships without a meow sound and meows in silence until you add one. *Add a sound* in the *Behaviour* section of the panel takes WAV, MP3, FLAC, Ogg and M4A files of up to 16 MiB, and keeps up to 32 of them. With several, Kerfur plays them in rounds: each round plays every sound once in a random order, and the same sound never plays twice in a row. The meow animation keeps its own timing, a little over a second and a half, whatever the length of the sound. Each sound in the list has a play button and a delete button. *Angry sound*, below the list, takes one more file of the same kinds: the sound the angry face plays in a loop. Choosing another replaces it. The sounds are kept in `meows/` under the application data directory (`~/.local/share/kidev/Kerfur/meows` on Linux), the angry one in its `angry` folder, and a sound file copied there by hand joins them at the next start. The web build keeps that directory in the browser's IndexedDB, where it survives a reload.

A web build served with an `assets/sounds/` folder beside its page offers the sound files in that folder as defaults. A file named `meow_` and a number (`meow_0.mp3`, `meow_1.wav`) is a meow sound, and the meows are offered in the order of their numbers. A file named `angry` (`angry.ogg`) is the angry sound, offered only while you have not chosen one. Kerfur ignores every other file in the folder, and both names take any of the suffixes above. List the files in `assets/sounds/index.json` as a JSON array of file names (`["meow_0.mp3", "meow_1.wav", "angry.ogg"]`), or let the web server generate the folder's index page. Each default is copied into the browser's storage once and tagged *default* in the panel. A default you delete stays deleted on later visits, and a file added to the folder later is offered on the next visit. Kerfur never replaces an angry sound you chose with the default one. Once you have deleted a default, *Restore defaults* brings back every default you deleted.

*Add an image*, further down the *Behaviour* section, takes PNG, JPEG, WebP, GIF and BMP files of up to 16 MiB and 8192 pixels on each side, and keeps up to 32 of them. Each image in the list has a button that shows it on the face and a delete button. The images are kept in `images/` under the application data directory (`~/.local/share/kidev/Kerfur/images` on Linux), and an image file copied there by hand joins them at the next start. The web build keeps that directory in IndexedDB too.

A web build served with an `assets/img/` folder beside its page offers every image file in that folder as a default. List them in `assets/img/index.json` as a JSON array of file names (`["stare.png", "sleepy.jpg"]`), or let the web server generate the folder's index page. The default images follow the rules of the default sounds: each is copied into the browser's storage once and tagged *default*, a default you delete stays deleted, and *Restore defaults* brings them back.

When the person followed leaves the picture, the eyes stay on the side where they were last seen for 1.5 seconds, then turn straight ahead with a blink.

The *Behaviour* section of the panel holds the meow sounds, the images, the greeting switch, the absence, the factor for time asleep and the delay before looking ahead.

### Hands and what is in them
For a person the gallery recognises, and for anybody at all who is alone in view, Kerfur first locates their hands from the pose keypoints. A hand sits about a third of a forearm past the wrist, along the forearm, and measures about eight tenths of one across. An arm reaching towards the camera projects to almost no length, and a box sized from it alone would miss the hand nearest the lens, the largest one in the frame and the one most likely to hold something. So the shoulders, the trunk, the eyes and the ears are measured too, each scaled by what a hand is worth against it, and the forearm's answer is kept only where the rest of the body agrees. The result is a region to look in, where the hand pipeline starts.

That region goes to MediaPipe's two model hand pipeline: a palm detector, and a landmark model that returns twenty-one points. Both are the ONNX exports from OpenCV Zoo, so they run on the `cv::dnn` already linked, and both are pinned by SHA-256 in [`assets/models.json`](assets/models.json) like every other stage. Upstream runs the palm detector across the whole frame. Kerfur gives it the region the skeleton found, which costs less and keeps the identity rule below.

Left and right are the subject's own. The pose model labels the arms of the person it sees, and it sees a mirror, so the arm it calls left is the subject's right. Kerfur swaps them where the hands are named: a hand reported as `left` is the one that person would raise when asked to raise their left, whichever side of the mirrored preview it appears on. Skills are written against that answer.

From the twenty-one points comes a grip: zero for a flat open hand, one for a closed fist, measured as how far each fingertip sits from the wrist relative to its own knuckle, which holds across distance and rotation. Measured open hands read below 0.07 and a fist saturates at 1.0. An open hand holds nothing, so the COCO object detector skips it.

For the other hands, the object detector sees a square crop around the hand. Its input has one fixed side, so a mug thirty pixels across in a frame 960 wide shrinks to thirteen pixels in the whole frame: enough to see an object, too few to name it. In a crop the same mug arrives at a hundred and fifty pixels, which is enough to call it a cup. An object counts as held only when it overlaps the hand; a mug on the desk in front of somebody is an object in the room. Grip is the cheap filter and overlap decides, because grip tells a fist from an open palm and cannot tell a fist from a fist around a mug.

On the Hailo accelerator CLIP names the whole crop instead, and an empty hand is one of its answers, so no overlap test applies; the box drawn around a held object is then the hand's, enlarged.

A name has to be seen twice in three looks before it is published. One pass over a small crop flickers between the two nearest classes (a cup and a bowl, a phone and a remote), and skills act on this name and Kerfur says it out loud.

The same points are counted as digits held out, from zero to five with the thumb, so a hand held up to say three reads as three and a thumbs up reads as one. The panel shows the count for every measured hand (`left 3/5`). The count is displayed and never acted on, so each digit is decided at a single line, and a hand between shapes still gets a number.

The same points are also read as a gesture: an open palm, a fist, a thumb up or down, a point, a victory, or a thumb and finger ring. Every rule is a ratio between two lengths of the same hand, so the answer holds at any distance and any rotation, and the set survives reflection: a thumb pointing up still points up in a mirror. A hand caught between two shapes reports no gesture, because a gesture gets acted on and a wrong one costs more than none.

The camera preview draws the twenty-one points as a hand skeleton over the body, with the fingertips and the wrist marked larger than the knuckles. Where the landmark model has measured a hand, its palm base replaces the pose model's wrist: both are the same joint, one guessed from a seventeen point body and one measured from a cropped hand, so the forearm ends where the hand begins. Both hand models are optional. When they are missing the forearm estimate stands alone, and the overlay draws it as a dimmed empty box. Two hands per frame get the landmark pass, chosen by rank and then by nearness (the order the eyes follow), so a room with four recognised people costs what a room with one costs.

Hands are read for recognised people, and for a stranger only while nobody else is in view, so a visitor can count fingers at the camera. With two or more people in the room, Kerfur notices its owner holding a mug and leaves what a stranger carries alone. *Vision > Hands of anyone alone in view* turns the stranger case off (saved as `Perception/loneStrangerHands`, on by default).

### Skills
A skill is a `.qml` file, read at start-up and editable without a rebuild. The bundled ones are in [`skills/`](skills/). [`skills/calories.qml`](skills/calories.qml) uses every part and works on its own: it keeps the day's count, answers questions about it, takes a correction, resets at midnight and warns when the limit is passed. A shortened version:

```qml
import Skills

Skill {
    id: day
    name: "calories"

    Variable { key: "caloriesOfTheDay"; defaultValue: 0 }

    Routine {
        dailyAt: "00:00"
        onTriggered: day.reset("caloriesOfTheDay")
    }

    Trigger {
        intent: "when asked about adding calories"
        phrases: ["add {amount} calories", "i ate {amount} calories"]
        onFired: captures => day.add("caloriesOfTheDay", captures.amount)
    }

    Trigger {
        intent: "when asked to set the number of calories per day"
        phrases: ["set my daily calorie limit to {amount}"]
        confirm: "Are you sure you want to set the daily calorie limit to {amount}?"
        onFired: captures => day.set("maxCaloriesPerDay", captures.amount)
    }

    Trigger {
        intent: "when asked about the current calories"
        onFired: day.say("You are at <caloriesOfTheDay> of <maxCaloriesPerDay> calories")
    }

    Watch {
        key: "caloriesOfTheDay"
        onChanged: value => {
            if (value > day.number("maxCaloriesPerDay"))
                day.say("That is past your daily limit of <maxCaloriesPerDay> calories.");
        }
    }
}
```

- `intent` is the request written as a sentence. It identifies the trigger, it is what a language model would be shown, and the matcher can match on it alone.
- `phrases` are the exact forms the local matcher recognises, with `{slot}` placeholders. A value becomes a number whether it was spoken as digits or as words, since Whisper writes "three hundred" as often as "300". The pattern "add {amount} calories" matches "hey kerfur could you add three hundred calories please".
- `confirm` asks before acting. The skill writes nothing until the person who was asked says yes, and only their answer counts: a second voice saying "yes" across the room is another sentence.
- `authority` is the lowest rank allowed to fire a trigger, zero by default. `Trigger.Anyone` opens it to strangers.
- `Routine` runs on the clock whether or not anybody is talking. `dailyAt` follows the wall clock and re-arms against it, so it neither drifts nor skips a midnight the machine slept through.
- `say` answers out loud, with `<variable>` and `{slot}` expanded. Kerfur has no voice yet, so the panel shows the sentence and `Skills.spoke` carries it.
- `Variable` and `Watch` declare and react to shared state. Everything lives on `Blackboard`, persisted to `blackboard.json` (in the browser's IndexedDB on the web build), and QML binds to it by name:

  ```qml
  readonly property real calories: Blackboard.values.caloriesOfTheDay
  onCaloriesChanged: ...
  ```
- `emitEvent` is the way out of the skill sandbox. A skill raises a named event on `Skills.eventRaised` and something outside acts on it, so a home automation system is reached through that event and a skill file can never stop the robot from starting. A skill that only talks, counts and answers needs none of it; `calories` raises `calorieLimitExceeded` for whoever wants it and works the same with nobody listening.

`LanguageBackend` matches skills. Its one implementation matches phrases and descriptions locally and offline, in a microsecond. The interface is asynchronous so that a language model can become a subclass that posts the same request and emits the same resolution, with every existing skill unchanged. The panel names the backend in use.

#### Adding a skill from the panel
*Add a skill* in the *Skills* section opens an editor on a small working skill. *Edit* opens any listed skill. *Save* compiles the text first and writes nothing when it does not compile; the error stays in the editor. A saved skill is named after its `name` (`name: "Good morning"` is saved as `good-morning.qml`) and loads at once.

Saved skills go to `skill-store/skills/` under the application data directory (`~/.local/share/kidev/Kerfur/skill-store/skills` on Linux), and the web build keeps that directory in the browser's IndexedDB, where it survives a reload. A saved file with the name of a bundled one replaces it, which is how a bundled skill is edited where its directory is read only; *Revert* deletes the copy and the bundled skill comes back. An added skill has *Remove*. A skill is QML and runs with Kerfur's own rights, so save only skills you have read.

The *Reload* button re-reads both directories, so a skill edited on disk takes effect without a rebuild or a restart.

### Build options
- `KERFUR_PLATFORM` is `pi`, `desktop`, `wasm` or `auto`.
- `KERFUR_PERCEPTION_BACKEND` is `cpu`, `hailo`, `none` or `auto`.
- The Hailo accelerator plugin is built on Linux whenever CMake finds HailoRT 5.1.1. For an unpacked `h10-hailort` package, set `HailoRT_ROOT` to its `usr` directory.

The CPU backend runs on the desktop and in the browser through OpenCV DNN.
