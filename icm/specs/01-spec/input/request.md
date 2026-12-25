# Request — 2026-12-25

Verbatim:

> read well my request and detail the plan into slices before starting:
>
> remove the extra testing that's hidring dev speed and in one run there should be only one release fix these rules, only once you are completly done and pushed to main do you ask the user if he wants to test the new features and state them.
>
> since we have auto discovery no need for qr in both apps keep only the share link as the user might want to use the browser, read ghostassist and use that mascot ghost in this app, not as a flying companion since we already have that but in loading screens etc use cute animations for that , also document the uses of that companion in icm template as it will be part of the identity of all our apps documents it's different states, moods etc with assets , add a rule every time a new mood / state is introduced it's has to be documented in the icmtemplate .
>
> now see how to add a chat to chat with anyone in the same network whom have the app,
>
> add a remote mouse/keyboard mode, and a remote controller mode (like the one used in android tvs but it gotta work for media control on both linux and windows as well for simple cmds general ones like vol up down , next back play pause etc..., the remote mode should also have trackpad and a keyboard for quick typing as well)
> the remote controller is the default when triggering this feature you press the 3 dots on the paired device even if it's an android android device (if possible) , and it would as if you connected a bluetooth controller
>
> add also the gamining controller mode it would as if you plugin the controller without the remote control part. also in all devices linux windows and android. windows dev can wait for now.
>
> add a talky walky like feature as well so two devices can also act as that when user press to send a vocal message that message is streamed directly instead of waiting for the user to accept like a audio call would. only if paired and this mode is on by both users , it would show if the user has the walky talky mode on many devices can join the same channel , and voice would only get sent when the user is pressing the button , make it's ui neat looking and in theme with a touch of military feel. on the same channel a user can invite other devices / people.
>
> shared folder / folders feature user can add a folder to be shared when an allowed device has permission he can view / download or edit that folder meaning upload or delete files , based on the user's setting for that folder , the user can just make it read only meaning paird users can only download form it. or only download and upload no remove
>
> user can connect to a remote device and use it like a speaker , or like webcam / mic .
>
> the app can cast a media to another device that device would either open it in the app or in a browser , (for example the computers would open it in the browser) casting videos or streaming a online video from the device doing the casting to the device receiving it, so the device doing the casting would be the only one downloading the media from the internet and sharing it on the local network with up to 5 people (devices) .
>
> make this app android tv compatible meaning it would run on android tvs and make use of their big screen.
>
> i know this is a massive update so do ask me about anything you didn't understand and do respect the icm guidelines make a very detailed planned for each slice , and make as many slices as needed . go ahead

## Answers given on 2026-12-25

| Question | Answer |
|---|---|
| How do other people's devices take part? | Add a friends list |
| How does a phone control another Android phone or TV? | Both ways: accessibility service over the network, and real Bluetooth |
| Which online videos can be cast? | Direct links and HLS from every device, plus yt-dlp on Linux when the owner installed it |
| What happens after the plan is written? | Show the plan first; after approval run every slice, push to main, one release |

Later the same day, during planning:

> once you're done with planning auto proceed, and don't stop until you ship it to main auto decide on any blocker , and report to me the decision made at the end
