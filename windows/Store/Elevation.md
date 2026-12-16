# Microsoft Store output permissions

The default Store build uses `runFullTrust`. If a destination denies writes, Zyl offers a Windows folder picker and saves the completed output in the selected location. Cancelling discards the temporary result. No privilege change is requested.

## Optional capability request

Microsoft reviews [allowElevation](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/app-capability-declarations) under strict criteria. Keep this variant separate from the default submission. Build both architectures with `windows/Store/build.ps1 -RequestElevation` and pass the two files ending in `-Elevation.msix` to `windows/Store/bundle.ps1`. The bundler rejects inconsistent capabilities. Use the regular bundle when the restricted capability is unavailable.

## Partner Center justification draft

Zyl is a desktop archive manager. Users sometimes choose a destination where their normal Windows account cannot create files. We request allowElevation to preserve the desktop application's ability to save new archives or extracted files to these user-selected locations after an explicit UAC confirmation.

Zyl starts at normal user integrity. Archive parsing, decompression, password handling and temporary storage remain in the normal process. Only the final write may request elevation. The separate Zyl.Publish.exe process verifies the caller's package and executable, reads staged output using the initiating user's token, rejects reparse points and creates new destination entries without overwriting existing files. A declined prompt cancels the operation. The helper does not install a service, start at sign-in or run archive contents.

## Reviewer checks

1. Create and extract a ZIP in a writable folder. Neither operation should prompt.
2. Select a test folder that permits writes only by administrators. Approve the Windows prompt for Zyl.Publish.exe and verify output content.
3. Repeat with a different output name and decline. Verify that the destination remains unchanged.
4. Run the same scenarios with the default package. Choose a writable folder in the picker, then repeat with Cancel.

Use a new, eligible package version for a real Store update. Local build artifacts do not establish Microsoft approval.
