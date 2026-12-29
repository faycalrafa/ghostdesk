# Request (2026-12-29, verbatim)

> find the cause and write a detailed plan for this,
> test the app an issue i noticed when i sent a file to my friend in a chat when he tried downloading it the chat speed dropped the speed of the download itself was very slow and his apps started crashing until i removed that file from my end chat , also when remote controlling a phone or casting it on a screen it doesn't have to at the same time in a call also it seems way to slow slower than traditional phone remote casting , also when i ask to see screen live it shows it directly when user accepts not ask if he wants to share just one tab or the whole desktop it should behave the same thing with remote control only with control off

"The cause" is that of the host service that hung for 90 s while stopping (found while installing 3.3.0).
