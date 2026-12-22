# ZYL Archive SDK for Node.js

Use Node.js 18+ and the matching zyl-sdk engine from the same SDK distribution.
Supply the absolute executable path. The package is ESM and includes TypeScript types.

```js
import { Archive } from 'zyl-archive-sdk';

const archive = new Archive('backup.zyl', {engine: '/opt/zyl/zyl-sdk'});
await archive.create('folder', {level:5, verify:true});
archive.verifySync();
console.log(await archive.list());
await archive.extract('new-folder');
```

Promise methods have blocking counterparts ending in Sync. Read individual files in
ranges of up to 64 MiB. Listing a large catalog can require substantial memory.
The complete API, engine build instructions and compatibility notes are in the SDK root README.
