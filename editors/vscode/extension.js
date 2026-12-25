// Starts gijk-lsp and connects it to VS Code. Everything about Gijk itself is in gijk-lsp.
const vscode = require('vscode');
const { LanguageClient, TransportKind } = require('vscode-languageclient/node');

let client;

async function start() {
  const settings = vscode.workspace.getConfiguration('gijk');
  const command = settings.get('serverPath') || 'gijk-lsp';
  client = new LanguageClient('gijk', 'Gijk', { command, transport: TransportKind.stdio }, {
    documentSelector: [{ language: 'gijk', scheme: 'file' }, { language: 'gijk', scheme: 'untitled' }],
    initializationOptions: { includeFolders: settings.get('includeFolders') },
    synchronize: { fileEvents: vscode.workspace.createFileSystemWatcher('**/*.{gijk,h}') },
  });
  try {
    await client.start();
  } catch {
    client = undefined;
    const settingsButton = 'Open the setting';
    const chosen = await vscode.window.showErrorMessage(
      `Gijk: \`${command}\` could not be started. Install Gijk, or say where gijk-lsp is in the setting "gijk.serverPath".`, settingsButton);
    if (chosen === settingsButton) vscode.commands.executeCommand('workbench.action.openSettings', 'gijk.serverPath');
  }
}

async function stop() {
  const old = client;
  client = undefined;
  if (old) await old.stop();
}

async function restart() {
  await stop();
  if (vscode.workspace.isTrusted) await start();
}

exports.activate = async context => {
  context.subscriptions.push(
    vscode.commands.registerCommand('gijk.restart', restart),
    vscode.workspace.onDidGrantWorkspaceTrust(restart),
    vscode.workspace.onDidChangeConfiguration(e => { if (e.affectsConfiguration('gijk')) restart(); }));
  if (vscode.workspace.isTrusted) await start();
};
exports.deactivate = stop;
