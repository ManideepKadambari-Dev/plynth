# Code signing policy

Free code signing provided by SignPath.io, certificate by SignPath Foundation

Plynth for Windows is signed with a certificate from the SignPath Foundation, through the SignPath.io service. A signed program shows the publisher in the Windows file properties and in the SmartScreen and installer prompts, and any change to the file after signing breaks the signature.

## What is signed

- `plynth.exe` and `plynth.com`, the app and the command line launcher (also the copy in the `cli` folder).
- `PlynthSetup.exe`, the installer.

The portable zip holds the same signed programs. Only files built by this project's own release workflow from the source in this repository are signed. Libraries from other projects are not signed with this certificate.

## Roles

| Role | Who | What they do |
|---|---|---|
| Authors | ManideepKadambari-Dev | Write the code that is built and signed. |
| Reviewers | ManideepKadambari-Dev | Review every change before it reaches the main branch. |
| Approvers | ManideepKadambari-Dev | Approve each signing request, one for each release. |

Contributors who are not in this table can propose changes in pull requests. Their changes are signed only after a reviewer has merged them.

## How a release is signed

1. A release is built by the GitHub Actions workflow in this repository from a version tag. The workflow runs on GitHub's own runners, from the tagged source.
2. The workflow sends the built programs to SignPath. SignPath checks that they come from this repository and this workflow.
3. An approver approves the signing request in SignPath.
4. The signed programs go into the installer and the zip, the installer is signed the same way, and the release draft is created with the checksums of every file.
5. The owner publishes the release.

Signing keys stay with SignPath and are never part of this repository or its build.

## Privacy

Plynth sends nothing about you or your projects. The one automatic request, the update check, and how to turn it off are described in the [privacy page](PRIVACY.md).

## Separate update signature

Plynth also checks each update installer against the project's own signature before it runs. This is separate from Windows code signing and applies to the update itself.

## Reporting a problem

If you think a signed Plynth file is harmful or wrongly signed, report it in an [issue](https://github.com/ManideepKadambari-Dev/plynth/issues).
