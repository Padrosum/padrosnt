import type {SidebarsConfig} from '@docusaurus/plugin-content-docs';

const sidebars: SidebarsConfig = {
  docs: [
    {type: 'category', label: 'Use it', collapsible: false, items: ['install', 'use', 'programs', 'windows-image']},
    {type: 'category', label: 'How it is made', collapsible: false, items: ['architecture', 'development', 'roadmap']},
  ],
};

export default sidebars;
