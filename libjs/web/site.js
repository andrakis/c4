// site.js - what the site the page is served from says about its defaults.
// The tree's own says nothing, so the page has its own defaults: among
// them the MMU on C4IX's systems unless ?mmu=0 (`mmu: false` here would
// leave it out by default; docs/c4ix-mmu.md 12).
//
// Where the disks are: the directories under src/c4bb/images (disk,
// games, ...) and under libjs/images (dos, ladder) are, by default, in
// the tree. A site that keeps them elsewhere says where with `images`
// and `ljimages`, each a URL in place of that directory, absolute or
// from the host's root ('/c4-disks/src/c4bb/images'): GitHub Pages' site
// has them in a repository of their own, andrakis/c4-disks, served beside
// it on the same host (libjs/pages.sh). Only the directories move; the
// images at the top of src/c4bb/images (c4ix32.c4r, accel.json, ...) do
// not. A host other than the page's would have to send the headers an
// isolated page needs of it (Cross-Origin-Resource-Policy, or CORS).
//
// The network's relay (net.js RelayPort): C4IX's systems get a network
// card on it by default, on wss://relay.jaithe.dev/ (c4's own relay)
// unless a site names another with `relay`, a ws:// or wss:// URL (an
// https page may open only wss://), or '/relay', its own server's
// (serve.mjs passes it on to a websockproxy). ?relay= overrides both.
export const SITE = {};
