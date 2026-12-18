import { HashSuffixPipe } from './hash-suffix.pipe';

describe('HashSuffixPipe', () => {
  it('create an instance', () => {
    const pipe = new HashSuffixPipe();
    expect(pipe).toBeTruthy();
  });

  it('formats chart ticks with a decimal point whatever the browser locale', () => {
    const original = Number.prototype.toLocaleString;
    // Simulate a French browser: the default locale would print "1,32".
    Number.prototype.toLocaleString = function (locales?: string | string[], options?: Intl.NumberFormatOptions) {
      return original.call(this, locales ?? 'fr-FR', options);
    };
    try {
      expect(HashSuffixPipe.transform(1320, { tickmark: true })).toBe('1.32 TH/s');
    } finally {
      Number.prototype.toLocaleString = original;
    }
  });
});
