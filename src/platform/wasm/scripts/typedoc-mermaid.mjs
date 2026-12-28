import { cp } from 'node:fs/promises';
import { join } from 'node:path';

export function load(app) {
  app.renderer.postRenderAsyncJobs.push(async (event) => {
    await cp(
      'node_modules/mermaid/dist',
      join(event.outputDirectory, 'assets', 'mermaid'),
      { recursive: true },
    );
  });
}
