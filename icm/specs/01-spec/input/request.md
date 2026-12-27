# Request (the owner's words, 2026-12-27)

first of all replace the current talki walki in the chat with a direct call instead,  in the talki walki view if one user starts a Channel , his all nearby devices views it and can join unless it's a locked group he request to join, and admin (or channel owner ) accept him in , by default the Chanel is open to any nearby devices,

add the full remote control of android phones if that's not possible remote stream the screen , make it an option can remote stream my screen with an added user or ask to remote view / control his screen with the call openned so they can talk to each other when helping or watching something togather, friends can view other friends's devices but they are taged with the username

and in the friends list only show the usernames not their devices , for example in this view nouh's devices are showing as two friends instead of one accepting a friend request from any device makes that guy a friend everywhere , on the friends view when a user is on the same network or a friend's network and is not yet your friend display the add friend button icon in the card right there and then and , from his side he views the friend request as a notification as well as in that fiend menu on his card it would show accept friend request as icon neatly

nearby detection doesn't seem to work at all i have a pixel and the oneplus 8t we can try it with later so what's the matter

devices on the same network but not in the same subnetwork doesn't seem to find each other , for example i put the oneplus 8t on the main network router the one sharing the internet via an Ethernet cable to loghtsout router gateway of parent is 192.168.1.1 and our router is 192.168.0.1

a different open source projet found at /home/faycal/perso/localsend/

can find every device on the network without issue even if that device is the hotspot , last time i tried finding a friend on the same network i share for him when he was in , i couldn't find him anymore ... study this project and make a proper plan to integrate this technique

re instantiate qr scanning for fast pairing , i remember requesting to an option to make the Desktop app a node server  for easy lookup and finding and also offline message sending where is that project at at the moment it should be an option in the settings with it's specific logs, nodes do talk to eachother and share their registry, not a history of the chats only what's in the pending queue , and jobs done , they all see based on a job's hash if that job was already executed by one of them so the same message doesn't get sent twice
also study how ZWormHole does discovery over internet without a central server find us the best option for this , devices not nearby or in the same localnetwork of the same tailscale network or other similar network , don't show up to you unless you write their username and device id that's if we find a free and decentralized way to do it so search and ask me quations to finalize the plan , but do write your finding in disk as you go
write a detailed plan for these additions and stop

## Answers of the owner (2026-12-27)

1. Pairs that cannot connect directly: "oky but is there a better way than tor , like something lighter similar to tor anwser this before continuing" → a computer in node mode relays; after that Nostr relays: "go for nostr" (findings F8, F10).
2. Whose waiting messages a node keeps: **anyone nearby**.
3. The call in a chat: "the call only and user can add either camera or screen sharing" → a voice call; during it either side can add camera or screen.
4. Releases: **one big release**.
5. "for the oneplus i have changed it's wifi network to the parent router living in 192.168.1.1 , check now if you can communicate with it's reachable at 192.168.1.19 but the app says it's online, finish the plan and stop" → tested, findings F9.
